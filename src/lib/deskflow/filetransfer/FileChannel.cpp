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
#include "io/IStream.h"

#include <algorithm>
#include <cstring>

namespace deskflow::filetransfer {

namespace {

constexpr auto kMsgOffer = "FOFR%4i%s";
constexpr auto kMsgAccept = "FACC%4i";
constexpr auto kMsgChunk = "FCHK%4i%s";
constexpr auto kMsgEndOfFile = "FEOF%4i%s";
constexpr auto kMsgConfirm = "FACK%4i%4i";
constexpr auto kMsgEnd = "FEND%4i";
constexpr auto kMsgDone = "FDON%4i";
constexpr auto kMsgCancel = "FCAN%4i%1i";
constexpr auto kMsgReject = "FREJ%4i%1i";

// seconds between reports of the progress
constexpr double kReportInterval = 0.5;

bool isMessage(const uint8_t *code, const char *message)
{
  return std::memcmp(code, message, 4) == 0;
}

// the number comes from the network
TransferError toError(uint8_t reason)
{
  return reason <= static_cast<uint8_t>(TransferError::CannotPaste) ? static_cast<TransferError>(reason)
                                                                    : TransferError::Unknown;
}

unsigned long long toPrintable(uint64_t bytes)
{
  return static_cast<unsigned long long>(bytes);
}

} // namespace

void FileChannel::Window::add(uint32_t size)
{
  sizes.push_back(size);
  bytes += size;
  ++count;
}

uint32_t FileChannel::Window::removeFirst()
{
  const auto size = sizes.front();
  sizes.pop_front();
  bytes -= size;
  return size;
}

FileChannel::FileChannel(IEventQueue *events, FileWorker &worker, std::unique_ptr<IStream> stream, Config config)
    : m_events(events),
      m_worker(worker),
      m_stream(std::move(stream)),
      m_config(std::move(config))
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
  if (m_open) {
    removeHandlers();
    m_open = false;
    m_stream->close();
  }
  cancelSending(TransferError::ConnectionLost);
  cancelReceiving(TransferError::ConnectionLost);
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
  cancelSending(TransferError::ConnectionLost);
  cancelReceiving(TransferError::ConnectionLost);
  removeHandlers();
  m_stream->close();

  // the owner deletes this object, which cannot happen while it is handling an event
  m_worker.runInEventLoop([closed = std::move(m_config.closed), alive = std::weak_ptr(m_alive)] {
    if (!alive.expired()) {
      closed();
    }
  });
}

void FileChannel::report(const TransferStatus &status) const
{
  if (m_config.status) {
    m_config.status(status);
  }
}

void FileChannel::reportFailure(TransferStatus status, TransferError reason) const
{
  status.state = deskflow::core::FileTransferState::Failed;
  status.error = reason;
  report(status);
}

//
// Sending
//

void FileChannel::send(const std::vector<std::string> &paths)
{
  cancelSending();
  if (!m_open) {
    return;
  }

  m_outgoing = std::make_unique<Outgoing>();
  m_outgoing->id = ++m_lastId;
  m_outgoing->copy = std::make_shared<OutgoingCopy>();

  m_worker.run([this, &worker = m_worker, alive = std::weak_ptr(m_alive), id = m_outgoing->id, copy = m_outgoing->copy,
                paths, maxSize = m_config.maxSize] {
    const auto error = copy->open(paths, maxSize);
    const auto manifest = error.has_value() ? std::string() : encodeManifest(copy->entries());
    worker.runInEventLoop([this, alive, id, error, manifest] {
      if (alive.expired() || m_outgoing == nullptr || m_outgoing->id != id) {
        return;
      }
      auto &status = m_outgoing->status;
      status.files = m_outgoing->copy->fileCount();
      status.totalBytes = m_outgoing->copy->totalSize();
      status.skipped = m_outgoing->copy->skipped();
      if (error.has_value()) {
        failSending(*error);
        return;
      }
      LOG_INFO("sending %u files, %llu bytes", status.files, toPrintable(status.totalBytes));
      if (status.skipped > 0) {
        LOG_WARN("left out %u items that are not regular files or directories", status.skipped);
      }
      report(status);
      ProtocolUtil::writef(m_stream.get(), kMsgOffer, id, &manifest);
    });
  });
}

void FileChannel::cancelSending(TransferError reason)
{
  if (m_outgoing != nullptr) {
    LOG_INFO("stopped sending the files");
    failSending(reason);
  }
}

void FileChannel::failSending(TransferError reason)
{
  const auto outgoing = std::move(m_outgoing);
  outgoing->copy->cancel();
  if (m_open) {
    ProtocolUtil::writef(m_stream.get(), kMsgCancel, outgoing->id, static_cast<uint8_t>(reason));
  }
  reportFailure(outgoing->status, reason);
}

void FileChannel::readNext()
{
  if (!m_outgoing->accepted || m_outgoing->reading || m_outgoing->finished || m_outgoing->window.isFull()) {
    return;
  }
  m_outgoing->reading = true;

  m_worker.run([this, &worker = m_worker, alive = std::weak_ptr(m_alive), id = m_outgoing->id,
                copy = m_outgoing->copy] {
    // there may be only directories
    std::optional<OutgoingCopy::Piece> piece;
    const bool empty = copy->isFinished();
    if (!empty) {
      piece = copy->read();
    }
    const bool finished = copy->isFinished();

    worker.runInEventLoop([this, alive, id, piece = std::move(piece), empty, finished] {
      if (alive.expired() || m_outgoing == nullptr || m_outgoing->id != id) {
        return;
      }
      if (!empty && !piece.has_value()) {
        failSending(TransferError::CannotRead);
        return;
      }
      m_outgoing->reading = false;
      if (piece.has_value()) {
        ProtocolUtil::writef(m_stream.get(), piece->end ? kMsgEndOfFile : kMsgChunk, id, &piece->data);
        m_outgoing->window.add(piece->end ? 0 : static_cast<uint32_t>(piece->data.size()));
      }
      if (finished) {
        ProtocolUtil::writef(m_stream.get(), kMsgEnd, id);
        m_outgoing->finished = true;
      }
      readNext();
    });
  });
}

bool FileChannel::handleConfirmation()
{
  uint32_t id = 0;
  uint32_t confirmed = 0;
  if (!ProtocolUtil::readf(m_stream.get(), kMsgConfirm + 4, &id, &confirmed)) {
    return false;
  }
  if (m_outgoing == nullptr || m_outgoing->id != id) {
    return true;
  }

  auto &window = m_outgoing->window;
  auto &status = m_outgoing->status;
  const auto waiting = window.count - confirmed;
  if (confirmed > window.count || waiting > window.sizes.size()) {
    return false;
  }
  while (window.sizes.size() > waiting) {
    status.doneBytes += window.removeFirst();
  }
  if (m_outgoing->sinceStatus.getTime() >= kReportInterval) {
    m_outgoing->sinceStatus.reset();
    status.state = deskflow::core::FileTransferState::Progress;
    report(status);
  }
  readNext();
  return true;
}

//
// Receiving
//

void FileChannel::cancelReceiving(TransferError reason)
{
  if (m_incoming != nullptr) {
    LOG_INFO("stopped receiving the files");
    rejectIncoming(reason);
  }
}

void FileChannel::rejectIncoming(TransferError reason)
{
  if (m_open) {
    ProtocolUtil::writef(m_stream.get(), kMsgReject, m_incoming->id, static_cast<uint8_t>(reason));
  }
  reportFailure(m_incoming->status, reason);
  discardIncoming();
}

void FileChannel::discardIncoming()
{
  if (m_incoming != nullptr) {
    m_worker.run([copy = m_incoming->copy] { copy->discard(); });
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
  auto entries = decodeManifest(data);
  if (!entries.has_value()) {
    return false;
  }

  // only one copy at a time, and the last one wins
  if (m_incoming != nullptr) {
    reportFailure(m_incoming->status, TransferError::Replaced);
    discardIncoming();
  }

  m_incoming = std::make_unique<Incoming>();
  m_incoming->id = id;
  m_incoming->copy = std::make_shared<IncomingCopy>();
  auto &status = m_incoming->status;
  status.receiving = true;
  for (const auto &entry : *entries) {
    if (!entry.directory) {
      ++status.files;
      status.totalBytes += entry.size;
      m_incoming->remaining.push_back(entry.size);
    }
  }

  if (!m_config.received) {
    LOG_WARN("refused the files, they cannot be pasted here");
    rejectIncoming(TransferError::TurnedOff);
    return true;
  }
  if (status.totalBytes > m_config.maxSize) {
    LOG_WARN("refused the files, they are larger than the limit");
    rejectIncoming(TransferError::TooLarge);
    return true;
  }

  LOG_INFO("receiving %u files, %llu bytes", status.files, toPrintable(status.totalBytes));
  report(status);

  m_worker.run([this, &worker = m_worker, alive = std::weak_ptr(m_alive), copy = m_incoming->copy,
                root = m_config.receiveRoot, entries = std::move(*entries)] {
    const auto error = copy->open(root, entries);
    worker.runInEventLoop([this, alive, copy, error] {
      if (alive.expired() || m_incoming == nullptr || m_incoming->copy != copy) {
        return;
      }
      if (error.has_value()) {
        rejectIncoming(*error);
        return;
      }
      m_incoming->ready = true;
      ProtocolUtil::writef(m_stream.get(), kMsgAccept, m_incoming->id);
    });
  });
  return true;
}

void FileChannel::write(std::function<std::optional<TransferError>(IncomingCopy &)> task)
{
  m_worker.run([this, &worker = m_worker, alive = std::weak_ptr(m_alive), copy = m_incoming->copy,
                task = std::move(task)] {
    const auto error = task(*copy);
    worker.runInEventLoop([this, alive, copy, error] {
      if (alive.expired() || m_incoming == nullptr || m_incoming->copy != copy) {
        return;
      }
      if (error.has_value()) {
        rejectIncoming(*error);
        return;
      }

      auto &window = m_incoming->window;
      auto &status = m_incoming->status;
      status.doneBytes += window.removeFirst();
      const auto confirmed = window.count - static_cast<uint32_t>(window.sizes.size());
      ProtocolUtil::writef(m_stream.get(), kMsgConfirm, m_incoming->id, confirmed);
      if (m_incoming->sinceStatus.getTime() >= kReportInterval) {
        m_incoming->sinceStatus.reset();
        status.state = deskflow::core::FileTransferState::Progress;
        report(status);
      }
    });
  });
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
  auto &remaining = m_incoming->remaining;
  if (!m_incoming->ready || m_incoming->finishing || m_incoming->window.isFull() || data.empty() ||
      data.size() > kChunkSize || remaining.empty() || data.size() > remaining.front()) {
    return false;
  }
  remaining.front() -= data.size();
  m_incoming->window.add(static_cast<uint32_t>(data.size()));

  write([data = std::move(data)](IncomingCopy &copy) {
    return copy.write(data) ? std::nullopt : std::optional(TransferError::CannotWrite);
  });
  return true;
}

bool FileChannel::handleEndOfFile()
{
  uint32_t id = 0;
  std::string digest;
  if (!ProtocolUtil::readf(m_stream.get(), kMsgEndOfFile + 4, &id, &digest)) {
    return false;
  }
  if (m_incoming == nullptr || m_incoming->id != id) {
    return true;
  }
  auto &remaining = m_incoming->remaining;
  if (!m_incoming->ready || m_incoming->finishing || m_incoming->window.isFull() || remaining.empty() ||
      remaining.front() != 0) {
    return false;
  }
  remaining.pop_front();
  m_incoming->window.add(0);

  write([digest](IncomingCopy &copy) { return copy.endFile(digest); });
  return true;
}

bool FileChannel::handleEnd()
{
  uint32_t id = 0;
  if (!ProtocolUtil::readf(m_stream.get(), kMsgEnd + 4, &id)) {
    return false;
  }
  if (m_incoming == nullptr || m_incoming->id != id) {
    return true;
  }
  if (!m_incoming->ready || m_incoming->finishing || !m_incoming->remaining.empty()) {
    return false;
  }
  m_incoming->finishing = true;

  m_worker.run([this, &worker = m_worker, alive = std::weak_ptr(m_alive), copy = m_incoming->copy] {
    const auto paths = copy->finish();
    worker.runInEventLoop([this, &worker, alive, copy, paths] {
      if (alive.expired() || m_incoming == nullptr || m_incoming->copy != copy) {
        // nobody is going to paste them any more
        worker.run([paths] { removeReceivedFiles(paths); });
        return;
      }
      if (paths.empty()) {
        rejectIncoming(TransferError::CannotWrite);
        return;
      }
      LOG_INFO("received the files, their SHA-256 match");
      ProtocolUtil::writef(m_stream.get(), kMsgDone, m_incoming->id);
      const auto status = m_incoming->status;
      m_incoming.reset();
      m_config.received(paths, status);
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
  if (isMessage(code, kMsgEndOfFile)) {
    return handleEndOfFile();
  }
  if (isMessage(code, kMsgEnd)) {
    return handleEnd();
  }
  if (isMessage(code, kMsgConfirm)) {
    return handleConfirmation();
  }

  uint32_t id = 0;
  if (isMessage(code, kMsgAccept)) {
    if (!ProtocolUtil::readf(m_stream.get(), kMsgAccept + 4, &id)) {
      return false;
    }
    if (m_outgoing != nullptr && m_outgoing->id == id) {
      m_outgoing->accepted = true;
      readNext();
    }
    return true;
  }
  if (isMessage(code, kMsgDone)) {
    if (!ProtocolUtil::readf(m_stream.get(), kMsgDone + 4, &id)) {
      return false;
    }
    if (m_outgoing != nullptr && m_outgoing->id == id) {
      LOG_INFO("the other computer received the files");
      const auto outgoing = std::move(m_outgoing);
      outgoing->status.state = deskflow::core::FileTransferState::Finished;
      outgoing->status.doneBytes = outgoing->status.totalBytes;
      report(outgoing->status);
    }
    return true;
  }

  uint8_t reason = 0;
  if (isMessage(code, kMsgReject)) {
    if (!ProtocolUtil::readf(m_stream.get(), kMsgReject + 4, &id, &reason)) {
      return false;
    }
    if (m_outgoing != nullptr && m_outgoing->id == id) {
      LOG_WARN("the other computer did not accept the files, reason=%u", reason);
      const auto outgoing = std::move(m_outgoing);
      outgoing->copy->cancel();
      reportFailure(outgoing->status, toError(reason));
    }
    return true;
  }
  if (isMessage(code, kMsgCancel)) {
    if (!ProtocolUtil::readf(m_stream.get(), kMsgCancel + 4, &id, &reason)) {
      return false;
    }
    if (m_incoming != nullptr && m_incoming->id == id) {
      LOG_INFO("the other computer stopped sending the files, reason=%u", reason);
      reportFailure(m_incoming->status, toError(reason));
      discardIncoming();
    } else if (toError(reason) != TransferError::Replaced && toError(reason) != TransferError::Cancelled) {
      // the user came here to paste them
      LOG_INFO("the other computer cannot send the files, reason=%u", reason);
      TransferStatus status;
      status.receiving = true;
      reportFailure(status, toError(reason));
    }
    return true;
  }
  return false;
}

} // namespace deskflow::filetransfer
