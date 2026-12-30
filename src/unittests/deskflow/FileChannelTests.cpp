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
#include <QElapsedTimer>
#include <QRandomGenerator>

#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

using namespace deskflow::filetransfer;

namespace {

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
    FileChannel::ReceivedHandler handler;
    if (receives) {
      handler = [this](const auto &path) { received.push_back(path); };
    }
    channel = std::make_unique<FileChannel>(
        &events, worker, std::move(stream), handler,
        [this] {
          closed = true;
          channel.reset();
        },
        root
    );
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
    if (code == "FACK") {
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

  void end(const std::string &digest, uint32_t id = 1)
  {
    ProtocolUtil::writef(&peer, "FEOF%4i%s", id, &digest);
  }

  TestEventQueue events;
  FileWorker worker{&events};
  PipeStream peer{events};
  std::vector<std::string> received;
  bool closed = false;
  std::unique_ptr<FileChannel> channel;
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

  const auto max = static_cast<qsizetype>(kMaxTransferSize);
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

  TestEventQueue events;
  FileWorker worker(&events);
  auto senderStream = std::make_unique<PipeStream>(events);
  auto receiverStream = std::make_unique<PipeStream>(events);
  PipeStream::join(*senderStream, *receiverStream);
  std::vector<std::string> received;
  FileChannel sender(&events, worker, std::move(senderStream), nullptr, [] {});
  FileChannel receiver(
      &events, worker, std::move(receiverStream), [&](const auto &file) { received.push_back(file); }, [] {}, m_root
  );

  sender.send(path.toStdString());
  QVERIFY(events.runUntil([&] { return !received.empty(); }, 20000));
  events.settle();

  QCOMPARE(received.size(), size_t(1));
  QFile file(QString::fromStdString(received.front()));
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
  TestEventQueue events;
  FileWorker worker(&events);
  auto senderStream = std::make_unique<PipeStream>(events);
  auto receiverStream = std::make_unique<PipeStream>(events);
  PipeStream::join(*senderStream, *receiverStream);
  std::vector<std::string> received;
  FileChannel sender(&events, worker, std::move(senderStream), nullptr, [] {});
  FileChannel receiver(
      &events, worker, std::move(receiverStream), [&](const auto &file) { received.push_back(file); }, [] {}, m_root
  );

  sender.send(makeFile(randomBytes(5000000), "first").toStdString());
  events.runUntil([this] { return !receivedItems().isEmpty(); });
  sender.send(makeFile("second", "second").toStdString());
  QVERIFY(events.runUntil([&] { return !received.empty(); }));
  events.settle();

  QCOMPARE(received.size(), size_t(1));
  QVERIFY(QString::fromStdString(received.front()).endsWith("/second"));
  QCOMPARE(receivedItems().size(), 1);
}

void FileChannelTests::send_unusableItem_offersNothing_data()
{
  QTest::addColumn<QString>("item");
  QTest::newRow("missing") << "missing";
  QTest::newRow("directory") << "directory";
  QTest::newRow("too large") << "large";
#if !defined(Q_OS_WIN)
  QTest::newRow("symbolic link") << "link";
#endif
}

void FileChannelTests::send_unusableItem_offersNothing()
{
  QFETCH(QString, item);
  QVERIFY(QDir(m_dir->path()).mkdir("directory"));
  QFile large(makeFile({}, "large"));
  QVERIFY(large.resize(static_cast<qint64>(kMaxTransferSize) + 1));
#if !defined(Q_OS_WIN)
  QVERIFY(QFile::link(makeFile("secret", "target"), m_dir->filePath("link")));
#endif

  Fixture test(m_root);
  test.channel->send(m_dir->filePath(item).toStdString());
  test.events.settle();

  QCOMPARE(test.peer.getSize(), 0U);
}

void FileChannelTests::send_noConfirmation_stopsAtWindow()
{
  Fixture test(m_root);
  test.channel->send(makeFile(QByteArray(kChunkSize * 20, 'x')).toStdString());
  QVERIFY(test.waitForMessage("FOFR"));
  test.skipBody("FOFR");
  ProtocolUtil::writef(&test.peer, "FACC%4i", 1);
  test.events.settle();

  const uint32_t message = 4 + 4 + 4 + kChunkSize;
  QCOMPARE(test.peer.getSize(), kWindow * message);

  ProtocolUtil::writef(&test.peer, "FACK%4i%4i", 1, 3);
  test.events.settle();
  QCOMPARE(test.peer.getSize(), (kWindow + 3) * message);
}

void FileChannelTests::send_fileShrinks_isCancelled()
{
  Fixture test(m_root);
  const auto path = makeFile(QByteArray(kChunkSize * 20, 'x'));
  test.channel->send(path.toStdString());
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
  test.chunk("evil");
  test.end(sha256("evil"));

  QVERIFY(test.waitForMessage("FREJ"));
  test.events.settle();
  QVERIFY(test.received.empty());
  QVERIFY(!QFile::exists(m_dir->filePath("evil")));
  QVERIFY(receivedItems().isEmpty());
}

void FileChannelTests::receive_tooLarge_isRejected()
{
  for (const auto size : {kMaxTransferSize + 1, uint64_t(1) << 63, UINT64_MAX}) {
    Fixture test(m_root);
    test.offer({{"a", size}});
    QVERIFY(test.waitForMessage("FREJ"));
    QVERIFY(receivedItems().isEmpty());
  }
}

void FileChannelTests::receive_severalFiles_isRejected()
{
  Fixture test(m_root);
  test.offer({{"a", 1}, {"b", 1}});
  QVERIFY(test.waitForMessage("FREJ"));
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
       {"too much data", "chunk too large", "empty chunk", "end too soon", "flood", "bad offer", "unknown message"}) {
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
    for (uint32_t i = 0; i < kWindow + 1; ++i) {
      test.chunk("x");
    }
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

void FileChannelTests::incomingFile_existingName_isNotOverwritten()
{
  IncomingFile incoming;
  QVERIFY(incoming.open(m_root, "a", 3));
  QCOMPARE(receivedItems().size(), 1);
  QFile existing(QStringLiteral("%1/%2/a").arg(m_root, receivedItems().front()));
  QVERIFY(existing.open(QIODevice::WriteOnly));
  existing.write("old");
  existing.close();

  QVERIFY(incoming.write("new"));
  QVERIFY(!incoming.finish(sha256("new")).has_value());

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

QTEST_GUILESS_MAIN(FileChannelTests)
