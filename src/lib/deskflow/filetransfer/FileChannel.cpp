/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileChannel.h"

#include "base/IEventQueue.h"
#include "base/Log.h"
#include "deskflow/DeskflowException.h"
#include "deskflow/ProtocolUtil.h"
#include "deskflow/filetransfer/FileManifest.h"
#include "io/IStream.h"

#include <cstring>

namespace deskflow::filetransfer {

namespace {

constexpr auto kMsgOffer = "FOFR%4i%s";
constexpr auto kMsgAccept = "FACC%4i";
constexpr auto kMsgChunk = "FCHK%4i%s";
constexpr auto kMsgConfirm = "FACK%4i%4i";
constexpr auto kMsgEnd = "FEOF%4i%s";
constexpr auto kMsgDone = "FDON%4i";
constexpr auto kMsgCancel = "FCAN%4i";
constexpr auto kMsgReject = "FREJ%4i";

bool isMessage(const uint8_t *code, const char *message)
{
  return std::memcmp(code, message, 4) == 0;
}

} // namespace

FileChannel::FileChannel(
    IEventQueue *events, FileWorker &worker, std::unique_ptr<IStream> stream, ReceivedHandler received,
    ClosedHandler closed, const QString &receiveRoot
)
    : m_events(events),
      m_worker(worker),
      m_stream(std::move(stream)),
      m_received(std::move(received)),
      m_closed(std::move(closed)),
      m_receiveRoot(receiveRoot)
{
  using enum EventTypes;
  void *target = m_stream->getEventTarget();
  m_events->addHandler(StreamInputReady, target, [this](const auto &) { handleData(); });
  for (const auto type :
       {StreamOutputError, StreamInputShutdown, StreamInputFormatError, StreamOutputShutdown, SocketDisconnected}) {
    m_events->addHandler(type, target, [this](const auto &) { close(); });
  }

  // there is no event for what arrived together with the hello
  if (m_stream->isReady()) {
    m_events->addEvent(Event(StreamInputReady, target));
  }
}

FileChannel::~FileChannel()
{
  discardIncoming();
  if (m_open) {
    removeHandlers();
    m_stream->close();
  }
}

void FileChannel::removeHandlers()
{
  using enum EventTypes;
  void *target = m_stream->getEventTarget();
  for (const auto type :
       {StreamInputReady, StreamOutputError, StreamInputShutdown, StreamInputFormatError, StreamOutputShutdown,
        SocketDisconnected}) {
    m_events->removeHandler(type, target);
  }
}

void FileChannel::close()
{
  if (!m_open) {
    return;
  }
  LOG_DEBUG("file connection closed");
  m_open = false;
  m_outgoing.reset();
  discardIncoming();
  removeHandlers();
  m_stream->close();

  // the owner deletes this object, which cannot happen while it is handling an event
  m_worker.runInEventLoop([closed = std::move(m_closed), alive = std::weak_ptr(m_alive)] {
    if (!alive.expired()) {
      closed();
    }
  });
}

//
// Sending
//

void FileChannel::send(const std::string &path)
{
  cancelSending();
  if (!m_open) {
    return;
  }

  m_outgoing = std::make_unique<Outgoing>();
  m_outgoing->id = ++m_lastId;
  m_outgoing->file = std::make_shared<OutgoingFile>();

  auto open = [this, &worker = m_worker, alive = std::weak_ptr(m_alive), id = m_outgoing->id, file = m_outgoing->file,
               path] {
    const bool ok = file->open(QString::fromStdString(path));
    worker.runInEventLoop([this, alive, id, ok] {
      if (alive.expired() || m_outgoing == nullptr || m_outgoing->id != id) {
        return;
      }
      if (!ok) {
        m_outgoing.reset();
        return;
      }
      LOG_INFO("sending a file, %llu bytes", static_cast<unsigned long long>(m_outgoing->file->size()));
      const auto manifest = encodeManifest({{m_outgoing->file->name(), m_outgoing->file->size()}});
      ProtocolUtil::writef(m_stream.get(), kMsgOffer, id, &manifest);
    });
  };
  m_worker.run(std::move(open));
}

void FileChannel::cancelSending()
{
  if (m_outgoing == nullptr) {
    return;
  }
  LOG_INFO("stopped sending the file");
  if (m_open) {
    ProtocolUtil::writef(m_stream.get(), kMsgCancel, m_outgoing->id);
  }
  m_outgoing.reset();
}

void FileChannel::readNextChunk()
{
  if (!m_outgoing->accepted || m_outgoing->reading || m_outgoing->finished ||
      m_outgoing->sent - m_outgoing->confirmed >= kWindow) {
    return;
  }
  m_outgoing->reading = true;

  auto read = [this, &worker = m_worker, alive = std::weak_ptr(m_alive), id = m_outgoing->id, file = m_outgoing->file] {
    std::optional<std::string> data = std::string();
    if (!file->isFinished()) {
      data = file->readChunk();
    }
    const bool finished = file->isFinished();
    const auto digest = data.has_value() && finished ? file->digest() : std::string();

    worker.runInEventLoop([this, alive, id, data = std::move(data), finished, digest] {
      if (alive.expired() || m_outgoing == nullptr || m_outgoing->id != id) {
        return;
      }
      if (!data.has_value()) {
        cancelSending();
        return;
      }
      m_outgoing->reading = false;
      if (!data->empty()) {
        ProtocolUtil::writef(m_stream.get(), kMsgChunk, id, &*data);
        ++m_outgoing->sent;
      }
      if (finished) {
        ProtocolUtil::writef(m_stream.get(), kMsgEnd, id, &digest);
        m_outgoing->finished = true;
      }
      readNextChunk();
    });
  };
  m_worker.run(std::move(read));
}

//
// Receiving
//

void FileChannel::cancelReceiving()
{
  if (m_incoming != nullptr) {
    LOG_INFO("stopped receiving the file");
    rejectIncoming();
  }
}

void FileChannel::rejectIncoming()
{
  if (m_open) {
    ProtocolUtil::writef(m_stream.get(), kMsgReject, m_incoming->id);
  }
  discardIncoming();
}

void FileChannel::discardIncoming()
{
  if (m_incoming != nullptr) {
    m_worker.run([file = m_incoming->file] { file->discard(); });
    m_incoming.reset();
  }
}

bool FileChannel::handleOffer()
{
  uint32_t id = 0;
  std::string data;
  if (!ProtocolUtil::readf(m_stream.get(), kMsgOffer + 4, &id, &data)) {
    return false;
  }
  const auto manifest = decodeManifest(data);
  if (!manifest.has_value()) {
    return false;
  }

  // only one copy at a time, and the last one wins
  discardIncoming();

  const auto &entry = manifest->front();
  const auto name = safeFileName(entry.name);
  if (m_received == nullptr || manifest->size() != 1 || entry.size > kMaxTransferSize || !name.has_value()) {
    LOG_WARN("refused a file, it is too large or has a name that is not allowed");
    ProtocolUtil::writef(m_stream.get(), kMsgReject, id);
    return true;
  }

  LOG_INFO("receiving a file, %llu bytes", static_cast<unsigned long long>(entry.size));
  m_incoming = std::make_unique<Incoming>();
  m_incoming->id = id;
  m_incoming->remaining = entry.size;
  m_incoming->file = std::make_shared<IncomingFile>();

  m_worker.run([this, &worker = m_worker, alive = std::weak_ptr(m_alive), file = m_incoming->file, root = m_receiveRoot,
                name = *name, size = entry.size] {
    const bool ok = file->open(root, name, size);
    worker.runInEventLoop([this, alive, file, ok] {
      if (alive.expired() || m_incoming == nullptr || m_incoming->file != file) {
        return;
      }
      if (!ok) {
        rejectIncoming();
        return;
      }
      m_incoming->ready = true;
      ProtocolUtil::writef(m_stream.get(), kMsgAccept, m_incoming->id);
    });
  });
  return true;
}

bool FileChannel::handleChunk()
{
  uint32_t id = 0;
  std::string data;
  if (!ProtocolUtil::readf(m_stream.get(), kMsgChunk + 4, &id, &data)) {
    return false;
  }

  // pieces of a cancelled copy can still be on their way
  if (m_incoming == nullptr || m_incoming->id != id) {
    return true;
  }

  // a well behaved sender never does any of this
  if (!m_incoming->ready || m_incoming->finishing || data.empty() || data.size() > kChunkSize ||
      data.size() > m_incoming->remaining || m_incoming->received - m_incoming->written >= kWindow) {
    return false;
  }
  m_incoming->remaining -= data.size();
  ++m_incoming->received;

  m_worker.run([this, &worker = m_worker, alive = std::weak_ptr(m_alive), file = m_incoming->file,
                data = std::move(data)] {
    const bool ok = file->write(data);
    worker.runInEventLoop([this, alive, file, ok] {
      if (alive.expired() || m_incoming == nullptr || m_incoming->file != file) {
        return;
      }
      if (!ok) {
        rejectIncoming();
        return;
      }
      ++m_incoming->written;
      ProtocolUtil::writef(m_stream.get(), kMsgConfirm, m_incoming->id, m_incoming->written);
    });
  });
  return true;
}

bool FileChannel::handleEnd()
{
  uint32_t id = 0;
  std::string digest;
  if (!ProtocolUtil::readf(m_stream.get(), kMsgEnd + 4, &id, &digest)) {
    return false;
  }
  if (m_incoming == nullptr || m_incoming->id != id) {
    return true;
  }
  if (!m_incoming->ready || m_incoming->finishing || m_incoming->remaining != 0) {
    return false;
  }
  m_incoming->finishing = true;

  m_worker.run([this, &worker = m_worker, alive = std::weak_ptr(m_alive), file = m_incoming->file, digest] {
    const auto path = file->finish(digest);
    worker.runInEventLoop([this, alive, file, path] {
      if (alive.expired() || m_incoming == nullptr || m_incoming->file != file) {
        return;
      }
      if (!path.has_value()) {
        rejectIncoming();
        return;
      }
      LOG_INFO("received the file, its SHA-256 matches");
      ProtocolUtil::writef(m_stream.get(), kMsgDone, m_incoming->id);
      m_incoming.reset();
      m_received(path->toStdString());
    });
  });
  return true;
}

//
// Messages
//

void FileChannel::handleData()
{
  uint8_t code[4];
  while (m_open) {
    const auto n = m_stream->read(code, sizeof(code));
    if (n == 0) {
      return;
    }

    bool ok = false;
    try {
      ok = n == sizeof(code) && handleMessage(code);
    } catch (const BadClientException &) {
      // too long, already logged
    }
    if (!ok) {
      LOG_WARN("protocol error in the file connection");
      close();
      return;
    }
  }
}

bool FileChannel::handleMessage(const uint8_t *code)
{
  if (isMessage(code, kMsgOffer)) {
    return handleOffer();
  }
  if (isMessage(code, kMsgChunk)) {
    return handleChunk();
  }
  if (isMessage(code, kMsgEnd)) {
    return handleEnd();
  }

  uint32_t id = 0;
  if (isMessage(code, kMsgConfirm)) {
    uint32_t confirmed = 0;
    if (!ProtocolUtil::readf(m_stream.get(), kMsgConfirm + 4, &id, &confirmed)) {
      return false;
    }
    if (m_outgoing != nullptr && m_outgoing->id == id) {
      if (confirmed < m_outgoing->confirmed || confirmed > m_outgoing->sent) {
        return false;
      }
      m_outgoing->confirmed = confirmed;
      readNextChunk();
    }
    return true;
  }

  // the rest only have the id
  if (!ProtocolUtil::readf(m_stream.get(), "%4i", &id)) {
    return false;
  }
  if (isMessage(code, kMsgAccept)) {
    if (m_outgoing != nullptr && m_outgoing->id == id) {
      m_outgoing->accepted = true;
      readNextChunk();
    }
    return true;
  }
  if (isMessage(code, kMsgDone)) {
    if (m_outgoing != nullptr && m_outgoing->id == id) {
      LOG_INFO("the other computer received the file");
      m_outgoing.reset();
    }
    return true;
  }
  if (isMessage(code, kMsgReject)) {
    if (m_outgoing != nullptr && m_outgoing->id == id) {
      LOG_WARN("the other computer did not accept the file");
      m_outgoing.reset();
    }
    return true;
  }
  if (isMessage(code, kMsgCancel)) {
    if (m_incoming != nullptr && m_incoming->id == id) {
      LOG_INFO("the other computer stopped sending the file");
      discardIncoming();
    }
    return true;
  }
  return false;
}

} // namespace deskflow::filetransfer
