/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileChannelTests.h"

#include "MockEventQueue.h"

#include "deskflow/ProtocolUtil.h"
#include "deskflow/filetransfer/FileChannel.h"
#include "deskflow/filetransfer/FileManifest.h"
#include "io/IStream.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QMap>
#include <QRandomGenerator>

#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

using namespace deskflow::filetransfer;
using State = deskflow::core::FileTransferState;

namespace {

constexpr uint64_t kMaxSize = 10 * 1024 * 1024;

// delivers events when asked to, in the thread of the test
class TestEventQueue : public MockEventQueue
{
public:
  ~TestEventQueue() override
  {
    for (const auto &event : m_queue) {
      Event::deleteData(event);
    }
  }

  void addHandler(EventTypes type, void *target, const EventHandler &handler) override
  {
    m_handlers[{type, target}] = handler;
  }

  void removeHandler(EventTypes type, void *target) override
  {
    m_handlers.erase({type, target});
  }

  void addEvent(Event &&event) override
  {
    std::scoped_lock lock{m_mutex};
    m_queue.push_back(std::move(event));
  }

  bool dispatchNext()
  {
    Event event;
    {
      std::scoped_lock lock{m_mutex};
      if (m_queue.empty()) {
        return false;
      }
      event = std::move(m_queue.front());
      m_queue.pop_front();
    }
    if (const auto index = m_handlers.find({event.getType(), event.getTarget()}); index != m_handlers.end()) {
      const auto handler = index->second;
      handler(event);
    }
    Event::deleteData(event);
    return true;
  }

  bool runUntil(const std::function<bool()> &done, int timeout = 5000)
  {
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
      if (timer.elapsed() > timeout) {
        return false;
      }
      if (!dispatchNext()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
    return true;
  }

  void settle()
  {
    runUntil([] { return false; }, 150);
  }

private:
  std::mutex m_mutex;
  std::deque<Event> m_queue;
  std::map<std::pair<EventTypes, void *>, EventHandler> m_handlers;
};

// one end of a connection in memory
class PipeStream : public deskflow::IStream
{
public:
  explicit PipeStream(TestEventQueue &events) : m_events(events)
  {
  }

  ~PipeStream() override
  {
    if (m_peer != nullptr) {
      m_peer->m_peer = nullptr;
    }
  }

  static void join(PipeStream &a, PipeStream &b)
  {
    a.m_peer = &b;
    b.m_peer = &a;
  }

  void close() override
  {
    if (m_peer != nullptr) {
      m_events.addEvent(Event(EventTypes::StreamInputShutdown, m_peer));
    }
  }

  uint32_t read(void *buffer, uint32_t n) override
  {
    n = std::min(n, getSize());
    if (buffer != nullptr) {
      m_input.copy(static_cast<char *>(buffer), n);
    }
    m_input.erase(0, n);
    return n;
  }

  void write(const void *buffer, uint32_t n) override
  {
    if (m_peer != nullptr) {
      m_peer->m_input.append(static_cast<const char *>(buffer), n);
      m_events.addEvent(Event(EventTypes::StreamInputReady, m_peer));
    }
  }

  void flush() override
  {
  }

  void shutdownInput() override
  {
  }

  void shutdownOutput() override
  {
  }

  void *getEventTarget() const override
  {
    return const_cast<PipeStream *>(this);
  }

  bool isReady() const override
  {
    return !m_input.empty();
  }

  uint32_t getSize() const override
  {
    return static_cast<uint32_t>(m_input.size());
  }

private:
  TestEventQueue &m_events;
  PipeStream *m_peer = nullptr;
  std::string m_input;
};

// a channel connected to a peer that the test controls by hand
struct Fixture
{
  explicit Fixture(const QString &root, bool receives = true)
  {
    auto stream = std::make_unique<PipeStream>(events);
    PipeStream::join(*stream, peer);
    FileChannel::Config config;
    if (receives) {
      config.received = [this](const auto &paths, const auto &) { received = paths; };
    }
    config.closed = [this] {
      closed = true;
      channel.reset();
    };
    config.status = [this](const auto &status) { statuses.push_back(status); };
    config.maxSize = kMaxSize;
    config.receiveRoot = root;
    channel = std::make_unique<FileChannel>(&events, worker, std::move(stream), std::move(config));
  }

  bool waitForMessage(const char *code)
  {
    return events.runUntil([&] {
      char data[4];
      while (peer.getSize() >= 4) {
        peer.read(data, 4);
        if (std::string(data, 4) == code) {
          return true;
        }
        skipBody(std::string(data, 4));
      }
      return false;
    });
  }

  void skipBody(const std::string &code)
  {
    uint32_t id = 0;
    uint32_t number = 0;
    std::string text;
    if (code == "FCAN" || code == "FREJ") {
      ProtocolUtil::readf(&peer, "%4i%1i", &id, &reason);
    } else if (code == "FACK") {
      ProtocolUtil::readf(&peer, "%4i%4i", &id, &number);
    } else if (code == "FOFR" || code == "FCHK" || code == "FEOF") {
      ProtocolUtil::readf(&peer, "%4i%s", &id, &text);
    } else {
      ProtocolUtil::readf(&peer, "%4i", &id);
    }
  }

  void offer(const std::vector<FileEntry> &entries, uint32_t id = 1)
  {
    const auto manifest = encodeManifest(entries);
    ProtocolUtil::writef(&peer, "FOFR%4i%s", id, &manifest);
  }

  void chunk(const std::string &data, uint32_t id = 1)
  {
    ProtocolUtil::writef(&peer, "FCHK%4i%s", id, &data);
  }

  bool waitForReason(const char *code, TransferError expected)
  {
    if (!waitForMessage(code)) {
      return false;
    }
    skipBody(code);
    return reason == static_cast<uint8_t>(expected);
  }

  void end(const std::string &digest, uint32_t id = 1)
  {
    ProtocolUtil::writef(&peer, "FEOF%4i%s", id, &digest);
  }

  TestEventQueue events;
  FileWorker worker{&events};
  PipeStream peer{events};
  std::vector<std::string> received;
  std::vector<TransferStatus> statuses;
  uint8_t reason = 0;
  bool closed = false;
  std::unique_ptr<FileChannel> channel;
};

// two channels connected to each other
struct Pair
{
  explicit Pair(const QString &root)
  {
    auto senderStream = std::make_unique<PipeStream>(events);
    auto receiverStream = std::make_unique<PipeStream>(events);
    PipeStream::join(*senderStream, *receiverStream);
    FileChannel::Config sending;
    sending.closed = [] {};
    sending.status = [this](const auto &status) { sent = status; };
    sending.maxSize = kMaxSize;
    sender = std::make_unique<FileChannel>(&events, worker, std::move(senderStream), std::move(sending));

    FileChannel::Config receiving;
    receiving.closed = [] {};
    receiving.maxSize = kMaxSize;
    receiving.receiveRoot = root;
    receiving.received = [this](const auto &paths, const auto &) { received.push_back(paths); };
    receiver = std::make_unique<FileChannel>(&events, worker, std::move(receiverStream), std::move(receiving));
  }

  TestEventQueue events;
  FileWorker worker{&events};
  std::unique_ptr<FileChannel> sender;
  std::unique_ptr<FileChannel> receiver;
  std::vector<std::vector<std::string>> received;
  TransferStatus sent;
};

std::string sha256(const std::string &data)
{
  return QCryptographicHash::hash(QByteArray::fromStdString(data), QCryptographicHash::Sha256).toStdString();
}

QByteArray randomBytes(qsizetype size)
{
  QByteArray data(size, '\0');
  for (auto &byte : data) {
    byte = static_cast<char>(QRandomGenerator::global()->generate());
  }
  return data;
}

} // namespace

void FileChannelTests::init()
{
  m_dir = std::make_unique<QTemporaryDir>();
  QVERIFY(m_dir->isValid());
  m_root = m_dir->filePath("received");
}

QString FileChannelTests::makeFile(const QByteArray &content, const QString &name)
{
  QFile file(m_dir->filePath(name));
  if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) {
    qFatal("cannot create the test file");
  }
  return file.fileName();
}

QStringList FileChannelTests::receivedItems() const
{
  return QDir(m_root).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
}

void FileChannelTests::send_arrivesComplete_data()
{
  QTest::addColumn<qsizetype>("size");
  QTest::addColumn<QString>("name");

  const auto max = static_cast<qsizetype>(kMaxSize);
  QTest::newRow("empty") << qsizetype(0) << QStringLiteral("empty.txt");
  QTest::newRow("one byte") << qsizetype(1) << QStringLiteral("año ñandú 😀.txt");
  QTest::newRow("one chunk") << qsizetype(kChunkSize) << QStringLiteral("a.bin");
  QTest::newRow("one chunk and a bit") << qsizetype(kChunkSize + 1) << QStringLiteral("a.bin");
  QTest::newRow("largest") << max << QStringLiteral("a.bin");
}

void FileChannelTests::send_arrivesComplete()
{
  QFETCH(qsizetype, size);
  QFETCH(QString, name);
  const auto content = randomBytes(size);
  const auto path = makeFile(content, name);

  Pair test(m_root);
  test.sender->send({path.toStdString()});
  QVERIFY(test.events.runUntil([&] { return !test.received.empty(); }, 20000));
  test.events.settle();

  QCOMPARE(test.sent.state, State::Finished);
  QCOMPARE(test.received.size(), size_t(1));
  QCOMPARE(test.received.front().size(), size_t(1));
  QFile file(QString::fromStdString(test.received.front().front()));
  QCOMPARE(QFileInfo(file).fileName(), name);
  QVERIFY(QFileInfo(file).absoluteFilePath().startsWith(QFileInfo(m_root).absoluteFilePath() + '/'));
  QVERIFY(file.open(QIODevice::ReadOnly));
  QVERIFY(file.readAll() == content);
  QCOMPARE(QFileInfo(file).dir().entryList(QDir::Files | QDir::Hidden).size(), 1);
#if !defined(Q_OS_WIN)
  QCOMPARE(file.permissions() & (QFile::ReadGroup | QFile::ReadOther | QFile::ExeOwner), QFile::Permissions());
#endif
}

void FileChannelTests::send_twice_lastOneArrives()
{
  Pair test(m_root);
  test.sender->send({makeFile(randomBytes(5000000), "first").toStdString()});
  test.events.runUntil([this] { return !receivedItems().isEmpty(); });
  test.sender->send({makeFile("second", "second").toStdString()});
  QVERIFY(test.events.runUntil([&] { return !test.received.empty(); }));
  test.events.settle();

  QCOMPARE(test.received.size(), size_t(1));
  QVERIFY(QString::fromStdString(test.received.front().front()).endsWith("/second"));
  QCOMPARE(receivedItems().size(), 1);
}

void FileChannelTests::send_directories_arriveComplete()
{
  // more files than messages can be waiting
  QMap<QString, QByteArray> files;
  for (int i = 0; i < 400; ++i) {
    files[QStringLiteral("carpeta ñ/sub %1/archivo %2.txt").arg(i % 7).arg(i)] = randomBytes(i * 10);
  }
  files["carpeta ñ/.oculto"] = "x";
  files["suelto.bin"] = randomBytes(300000);
  QVERIFY(QDir(m_dir->path()).mkpath("source/carpeta ñ/vacía/más vacía"));
  for (const auto &[name, content] : files.asKeyValueRange()) {
    const QFileInfo info(m_dir->filePath("source/" + name));
    QVERIFY(info.dir().mkpath("."));
    QFile file(info.filePath());
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
  }
#if !defined(Q_OS_WIN)
  // what is behind a link was not copied
  QVERIFY(QFile::link("/etc", m_dir->filePath("source/carpeta ñ/enlace")));
#endif

  Pair test(m_root);
  test.sender->send(
      {m_dir->filePath("source/carpeta ñ").toStdString() + "/", m_dir->filePath("source/suelto.bin").toStdString()}
  );
  QVERIFY(test.events.runUntil([&] { return !test.received.empty(); }, 20000));
  test.events.settle();

  QCOMPARE(test.received.front().size(), size_t(2));
  QCOMPARE(test.sent.files, uint32_t(files.size()));
  QCOMPARE(test.sent.doneBytes, test.sent.totalBytes);
#if !defined(Q_OS_WIN)
  QCOMPARE(test.sent.skipped, 1U);
#endif
  const auto root = QFileInfo(QString::fromStdString(test.received.front().front())).dir();
  QDirIterator iterator(
      root.path(), QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories
  );
  int found = 0;
  while (iterator.hasNext()) {
    iterator.next();
    if (iterator.fileInfo().isFile()) {
      ++found;
      QFile file(iterator.filePath());
      QVERIFY(file.open(QIODevice::ReadOnly));
      QVERIFY(file.readAll() == files.value(root.relativeFilePath(iterator.filePath())));
    }
  }
  QCOMPARE(found, files.size());
  QVERIFY(QFileInfo(root.filePath("carpeta ñ/vacía/más vacía")).isDir());
}

void FileChannelTests::send_emptyDirectory_arrives()
{
  QVERIFY(QDir(m_dir->path()).mkdir("directory"));
  Pair test(m_root);
  test.sender->send({m_dir->filePath("directory").toStdString()});
  QVERIFY(test.events.runUntil([&] { return !test.received.empty(); }));
  QVERIFY(QFileInfo(QString::fromStdString(test.received.front().front())).isDir());
}

void FileChannelTests::cancel_eitherSide_leavesNothing_data()
{
  QTest::addColumn<bool>("receiver");
  QTest::newRow("sender") << false;
  QTest::newRow("receiver") << true;
}

void FileChannelTests::cancel_eitherSide_leavesNothing()
{
  QFETCH(bool, receiver);
  Pair test(m_root);
  test.sender->send({makeFile(randomBytes(5000000)).toStdString()});
  QVERIFY(test.events.runUntil([this] { return !receivedItems().isEmpty(); }));
  if (receiver) {
    test.receiver->cancelReceiving(TransferError::Cancelled);
  } else {
    test.sender->cancelSending(TransferError::Cancelled);
  }
  QVERIFY(test.events.runUntil([this] { return receivedItems().isEmpty(); }));
  test.events.settle();

  QCOMPARE(test.sent.state, State::Failed);
  QCOMPARE(test.sent.error, TransferError::Cancelled);
  QVERIFY(test.received.empty());
  QVERIFY(receivedItems().isEmpty());
}

void FileChannelTests::send_unusableItem_offersNothing_data()
{
  QTest::addColumn<QStringList>("items");
  QTest::addColumn<TransferError>("error");
  QTest::newRow("missing") << QStringList{"missing"} << TransferError::CannotRead;
  QTest::newRow("too large") << QStringList{"large"} << TransferError::TooLarge;
  QTest::newRow("too large together") << QStringList{"half", "half", "half"} << TransferError::TooLarge;
  QTest::newRow("too large inside") << QStringList{"directory"} << TransferError::TooLarge;
  QTest::newRow("too many") << QStringList(kMaxManifestEntries + 1, "half0") << TransferError::TooManyFiles;
#if !defined(Q_OS_WIN)
  QTest::newRow("symbolic link") << QStringList{"link"} << TransferError::CannotRead;
#endif
}

void FileChannelTests::send_unusableItem_offersNothing()
{
  QFETCH(QStringList, items);
  QFETCH(TransferError, error);
  QVERIFY(QDir(m_dir->path()).mkdir("directory"));
  makeFile({}, "half0");
  QVERIFY(QFile::resize(makeFile({}, "half"), kMaxSize / 2));
  QVERIFY(QFile::resize(makeFile({}, "directory/large"), kMaxSize + 1));
  QFile large(makeFile({}, "large"));
  QVERIFY(large.resize(static_cast<qint64>(kMaxSize) + 1));
#if !defined(Q_OS_WIN)
  QVERIFY(QFile::link(makeFile("secret", "target"), m_dir->filePath("link")));
#endif

  Fixture test(m_root);
  std::vector<std::string> paths;
  for (const auto &item : items) {
    paths.push_back(m_dir->filePath(item).toStdString());
  }
  test.channel->send(paths);

  // the other computer is told, because the user is there
  QVERIFY(test.waitForReason("FCAN", error));
  QCOMPARE(test.peer.getSize(), 0U);
  QCOMPARE(test.statuses.size(), size_t(1));
  QCOMPARE(test.statuses.front().error, error);
}

void FileChannelTests::send_noConfirmation_stopsAtWindow()
{
  Fixture test(m_root);
  test.channel->send({makeFile(QByteArray(kChunkSize * 20, 'x')).toStdString()});
  QVERIFY(test.waitForMessage("FOFR"));
  test.skipBody("FOFR");
  ProtocolUtil::writef(&test.peer, "FACC%4i", 1);
  test.events.settle();

  const uint32_t message = 4 + 4 + 4 + kChunkSize;
  QCOMPARE(test.peer.getSize(), kWindowBytes / kChunkSize * message);

  ProtocolUtil::writef(&test.peer, "FACK%4i%4i", 1, 3);
  test.events.settle();
  QCOMPARE(test.peer.getSize(), (kWindowBytes / kChunkSize + 3) * message);
}

void FileChannelTests::send_fileShrinks_isCancelled()
{
  Fixture test(m_root);
  const auto path = makeFile(QByteArray(kChunkSize * 20, 'x'));
  test.channel->send({path.toStdString()});
  QVERIFY(test.waitForMessage("FOFR"));
  test.skipBody("FOFR");
  QVERIFY(QFile::resize(path, 10));
  ProtocolUtil::writef(&test.peer, "FACC%4i", 1);

  QVERIFY(test.waitForMessage("FCAN"));
}

void FileChannelTests::receive_unsafeName_isRejected_data()
{
  QTest::addColumn<QByteArray>("name");
  QTest::newRow("parent") << QByteArray("../evil");
  QTest::newRow("absolute") << m_root.toUtf8() + QByteArray("/tmp/evil");
  QTest::newRow("windows parent") << QByteArray("..\\evil");
  QTest::newRow("parent directory") << QByteArray("..");
}

void FileChannelTests::receive_unsafeName_isRejected()
{
  QFETCH(QByteArray, name);
  Fixture test(m_root);
  test.offer({{name.toStdString(), 4}});
  QVERIFY(test.waitForReason("FREJ", TransferError::NameNotAllowed));
  test.chunk("evil");
  test.end(sha256("evil"));
  test.events.settle();
  QVERIFY(test.received.empty());
  QVERIFY(!QFile::exists(m_dir->filePath("evil")));
  QVERIFY(receivedItems().isEmpty());
}

void FileChannelTests::receive_tooLarge_isRejected()
{
  for (const auto size : {kMaxSize + 1, uint64_t(1) << 63, UINT64_MAX}) {
    Fixture test(m_root);
    test.offer({{"a", size}});
    QVERIFY(test.waitForMessage("FREJ"));
    QVERIFY(receivedItems().isEmpty());
  }
}

void FileChannelTests::receive_unsafeDirectory_isRejected()
{
  Fixture test(m_root);
  test.offer({{"a", 0, true}, {"..", 0, true, 0}, {"evil", 4, false, 1}});
  QVERIFY(test.waitForReason("FREJ", TransferError::NameNotAllowed));
  QVERIFY(receivedItems().isEmpty());
}

void FileChannelTests::receive_sameNames_getNumbers()
{
  // the name of the temporary file is taken too
  Fixture test(m_root);
  test.offer(
      {{"a.b.txt", 0}, {"a.b.txt", 0}, {"a.b.txt", 0}, {".deskflow-incoming.part", 0}, {"d", 0, true}, {"d", 0, true}}
  );
  QVERIFY(test.waitForMessage("FACC"));
  test.skipBody("FACC");
  for (int i = 0; i < 4; ++i) {
    test.end(sha256(""));
  }
  ProtocolUtil::writef(&test.peer, "FEND%4i", 1);
  QVERIFY(test.waitForMessage("FDON"));

  QStringList names;
  for (const auto &path : test.received) {
    names << QFileInfo(QString::fromStdString(path)).fileName();
    QVERIFY(QFileInfo::exists(QString::fromStdString(path)));
  }
  QCOMPARE(names, QStringList({"a.b.txt", "a.b (2).txt", "a.b (3).txt", ".deskflow-incoming (2).part", "d", "d (2)"}));
}

void FileChannelTests::receive_namesForWindows_areChanged()
{
#if defined(Q_OS_WIN)
  IncomingCopy incoming;
  QVERIFY(!incoming.open(m_root, {{"A.txt", 0}, {"a.txt", 0}, {"xx:y", 0}, {"nul", 0, true}, {"b.", 0, false, 3}}));
  for (int i = 0; i < 4; ++i) {
    QVERIFY(!incoming.endFile(sha256("")).has_value());
  }
  QStringList names;
  for (const auto &path : incoming.finish()) {
    names << QFileInfo(QString::fromStdString(path)).fileName();
  }
  QCOMPARE(names, QStringList({"A.txt", "a (2).txt", "xx_y", "_nul"}));
#else
  QSKIP("only Windows changes them");
#endif
}

void FileChannelTests::receive_cancelWithReason_isReported()
{
  // the other computer could not even offer them
  Fixture test(m_root);
  ProtocolUtil::writef(&test.peer, "FCAN%4i%1i", 1, 3);
  ProtocolUtil::writef(&test.peer, "FCAN%4i%1i", 1, 200);
  test.events.settle();
  QCOMPARE(test.statuses.size(), size_t(2));
  QVERIFY(test.statuses[0].receiving);
  QCOMPARE(test.statuses[0].error, TransferError::TooLarge);
  QCOMPARE(test.statuses[1].error, TransferError::Unknown);
}

void FileChannelTests::receive_noHandler_isRejected()
{
  Fixture test(m_root, false);
  test.offer({{"a", 1}});
  QVERIFY(test.waitForMessage("FREJ"));
  QVERIFY(receivedItems().isEmpty());
}

void FileChannelTests::receive_wrongDigest_leavesNothing()
{
  Fixture test(m_root);
  test.offer({{"a", 4}});
  QVERIFY(test.waitForMessage("FACC"));
  test.skipBody("FACC");
  test.chunk("data");
  test.end(sha256("other"));

  QVERIFY(test.waitForMessage("FREJ"));
  QVERIFY(test.events.runUntil([this] { return receivedItems().isEmpty(); }));
  QVERIFY(test.received.empty());
}

void FileChannelTests::receive_cancelled_leavesNothing()
{
  Fixture test(m_root);
  test.offer({{"a", 8}});
  QVERIFY(test.waitForMessage("FACC"));
  test.skipBody("FACC");
  test.chunk("data");
  QVERIFY(test.waitForMessage("FACK"));
  QCOMPARE(receivedItems().size(), 1);
  test.skipBody("FACK");

  // something else is copied here, and what was on its way still arrives
  test.channel->cancelReceiving();
  test.chunk("data");
  test.end(sha256("datadata"));

  QVERIFY(test.waitForMessage("FREJ"));
  QVERIFY(test.events.runUntil([this] { return receivedItems().isEmpty(); }));
  test.events.settle();
  QVERIFY(test.received.empty());
  QVERIFY(!test.closed);
}

void FileChannelTests::receive_connectionLost_leavesNothing()
{
  Fixture test(m_root);
  test.offer({{"a", 8}});
  QVERIFY(test.waitForMessage("FACC"));
  test.skipBody("FACC");
  test.chunk("data");
  QVERIFY(test.waitForMessage("FACK"));

  test.peer.close();
  QVERIFY(test.events.runUntil([&] { return test.closed; }));
  QVERIFY(test.events.runUntil([this] { return receivedItems().isEmpty(); }));
}

void FileChannelTests::receive_misbehavingSender_isDisconnected_data()
{
  QTest::addColumn<QString>("what");
  for (const auto *what :
       {"too much data", "chunk too large", "empty chunk", "end too soon", "flood", "bytes flood", "missing file",
        "bad offer", "unknown message"}) {
    QTest::newRow(what) << QString(what);
  }
}

void FileChannelTests::receive_misbehavingSender_isDisconnected()
{
  QFETCH(QString, what);
  Fixture test(m_root);
  test.offer({{"a", kChunkSize * 20}});
  QVERIFY(test.waitForMessage("FACC"));
  test.skipBody("FACC");

  if (what == "too much data") {
    test.offer({{"b", 3}}, 2);
    QVERIFY(test.waitForMessage("FACC"));
    test.chunk("four", 2);
  } else if (what == "chunk too large") {
    test.chunk(std::string(kChunkSize + 1, 'x'));
  } else if (what == "empty chunk") {
    test.chunk("");
  } else if (what == "end too soon") {
    test.end(sha256(""));
  } else if (what == "flood") {
    // all of them are handled at once, before the disk confirms any
    for (uint32_t i = 0; i < kWindowMessages + 1; ++i) {
      test.chunk("x");
    }
  } else if (what == "bytes flood") {
    for (uint32_t i = 0; i < kWindowBytes / kChunkSize + 1; ++i) {
      test.chunk(std::string(kChunkSize, 'x'));
    }
  } else if (what == "missing file") {
    ProtocolUtil::writef(&test.peer, "FEND%4i", 1);
  } else if (what == "bad offer") {
    const std::string manifest = "garbage";
    ProtocolUtil::writef(&test.peer, "FOFR%4i%s", 3, &manifest);
  } else {
    ProtocolUtil::writef(&test.peer, "XXXX%4i", 1);
  }

  QVERIFY(test.events.runUntil([&] { return test.closed; }));
  QVERIFY(test.events.runUntil([this] { return receivedItems().isEmpty(); }));
  QVERIFY(test.received.empty());
}

void FileChannelTests::incomingCopy_existingName_isNotOverwritten()
{
  IncomingCopy incoming;
  QVERIFY(!incoming.open(m_root, {{"a", 3}}).has_value());
  QCOMPARE(receivedItems().size(), 1);
  QFile existing(QStringLiteral("%1/%2/a").arg(m_root, receivedItems().front()));
  QVERIFY(existing.open(QIODevice::WriteOnly));
  existing.write("old");
  existing.close();

  QVERIFY(incoming.write("new"));
  QVERIFY(incoming.endFile(sha256("new")).has_value());
  QVERIFY(incoming.finish().empty());

  QVERIFY(existing.open(QIODevice::ReadOnly));
  QCOMPARE(existing.readAll(), QByteArray("old"));
}

void FileChannelTests::removeOldReceivedFiles_onlyOldOnes()
{
  const auto oldName = QString(32, 'a');
  const auto recentName = QString(32, 'b');
  const auto usedName = QString(32, 'c');
  const QStringList names = {oldName, recentName, usedName, QStringLiteral("not ours")};
  for (const auto &name : names) {
    QVERIFY(QDir().mkpath(m_root + '/' + name));
    QFile file(m_root + '/' + name + "/file");
    QVERIFY(file.open(QIODevice::WriteOnly));
  }
  using namespace std::chrono;
  const auto old = std::filesystem::file_time_type::clock::now() - hours(25);
  for (const auto &name : {oldName, usedName, names.last()}) {
    std::filesystem::last_write_time(std::filesystem::path((m_root + '/' + name).toStdU16String()), old);
  }

  // on Windows the paths of the clipboard have the other separator
  removeOldReceivedFiles(m_root, {"C:\\" + usedName.toStdString() + "\\file"});

  auto left = receivedItems();
  left.sort();
  QCOMPARE(left, QStringList({recentName, usedName, names.last()}));
}

void FileChannelTests::removeReceivedFiles_onlyOurs()
{
  const QStringList names = {QString(32, 'a'), QStringLiteral("not ours")};
  for (const auto &name : names) {
    QVERIFY(QDir().mkpath(m_root + '/' + name));
    removeReceivedFiles({(m_root + '/' + name + "/file").toStdString()});
  }
  QCOMPARE(receivedItems(), QStringList{names.last()});
}

QTEST_GUILESS_MAIN(FileChannelTests)
