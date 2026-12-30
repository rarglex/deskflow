/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "client/ClientFileTransfer.h"

#include "base/IEventQueue.h"
#include "base/Log.h"
#include "common/Settings.h"
#include "deskflow/Computer.h"
#include "deskflow/PacketStreamFilter.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "deskflow/filetransfer/PasteFiles.h"
#include "net/IDataSocket.h"
#include "net/NetworkAddress.h"

#include <algorithm>

using deskflow::filetransfer::FileChannel;
using deskflow::filetransfer::FileWorker;

namespace {

constexpr double kConnectTimeout = 10.0;
constexpr double kFirstRetryDelay = 5.0;
constexpr double kMaxRetryDelay = 60.0;

} // namespace

ClientFileTransfer::ClientFileTransfer(
    IEventQueue *events, deskflow::Computer *computer, CreateSocket createSocket, RequestToken requestToken,
    ClearClipboard clearClipboard
)
    : m_events(events),
      m_computer(computer),
      m_createSocket(std::move(createSocket)),
      m_requestToken(std::move(requestToken)),
      m_clearClipboard(std::move(clearClipboard)),
      m_retryDelay(kFirstRetryDelay)
{
  m_events->addHandler(EventTypes::FileTransferCancel, m_events->getSystemTarget(), [this](const auto &) {
    cancelByUser();
  });
}

ClientFileTransfer::~ClientFileTransfer()
{
  m_events->removeHandler(EventTypes::FileTransferCancel, m_events->getSystemTarget());
  disconnect();
}

void ClientFileTransfer::cancelByUser()
{
  if (m_channel != nullptr) {
    m_channel->cancelSending(deskflow::filetransfer::TransferError::Cancelled);
    m_channel->cancelReceiving(deskflow::filetransfer::TransferError::Cancelled);
  }
}

bool ClientFileTransfer::isAvailable() const
{
  return Settings::value(Settings::Core::FileClipboard).toBool() &&
         Settings::value(Settings::Security::TlsEnabled).toBool() && m_computer->canPasteFiles();
}

void ClientFileTransfer::setServerSupport(bool supported)
{
  if (supported == m_supported) {
    return;
  }
  if (supported && !m_computer->canPasteFiles()) {
    LOG_WARN("cannot copy files in this session, on linux only X11 (Xorg) sessions can");
    return;
  }
  if (supported && !isAvailable()) {
    LOG_INFO("copying files is turned off in the settings, or TLS is");
    return;
  }
  if (!supported) {
    disconnect();
    return;
  }
  m_supported = true;

  // the oldest files are deleted once per run, before receiving any
  if (m_worker == nullptr) {
    m_worker = std::make_unique<FileWorker>(m_events);
    deskflow::filetransfer::cleanReceivedFiles(*m_computer, *m_worker);
  }
  request();
}

void ClientFileTransfer::request()
{
  stopTimer();

  // covers waiting for the token too
  startTimer(kConnectTimeout, &ClientFileTransfer::fail);
  m_requestToken();
}

void ClientFileTransfer::connect(const NetworkAddress &address, const std::string &token)
{
  if (!m_supported || m_stream != nullptr || m_channel != nullptr || token.empty()) {
    return;
  }
  LOG_DEBUG("opening the connection for files");
  m_token = token;

  try {
    IDataSocket *socket = m_createSocket();
    m_stream = std::make_unique<PacketStreamFilter>(m_events, socket, true);

    using enum EventTypes;
    void *target = m_stream->getEventTarget();
    m_events->addHandler(DataSocketSecureConnected, target, [this](const auto &) { handleConnected(); });
    m_events->addHandler(DataSocketConnectionFailed, target, [this](const auto &e) { handleConnectionFailed(e); });
    m_events->addHandler(StreamInputReady, target, [this](const auto &) { handleHello(); });
    for (const auto type :
         {StreamOutputError, StreamInputShutdown, StreamInputFormatError, StreamOutputShutdown, SocketDisconnected}) {
      m_events->addHandler(type, target, [this](const auto &) { fail(); });
    }

    socket->connect(address);
  } catch (const BaseException &e) {
    LOG_DEBUG("%s", e.what());
    fail();
  }
}

void ClientFileTransfer::disconnect()
{
  m_supported = false;
  m_sentVersion.reset();
  m_retryDelay = kFirstRetryDelay;
  stopTimer();
  closeStream();
  m_channel.reset();
}

void ClientFileTransfer::clipboardGrabbed()
{
  m_sentVersion.reset();
  if (m_channel != nullptr) {
    m_channel->cancelReceiving();
    m_channel->cancelSending();
  }
}

void ClientFileTransfer::sendCopiedFiles()
{
  if (!m_supported || m_sentVersion == m_computer->getClipboardVersion()) {
    return;
  }

  // we are not told when something is copied twice in a row, so this may be the first notice
  const bool noticed = !m_sentVersion.has_value();
  if (m_channel != nullptr) {
    m_channel->cancelSending();
  }

  const auto files = m_computer->getClipboardFiles();
  m_sentVersion = m_computer->getClipboardVersion();
  if (files.empty()) {
    return;
  }
  if (!noticed) {
    m_clearClipboard();
  }
  if (m_channel == nullptr) {
    LOG_WARN("not sending the copied files, there is no connection for files now");
    m_sentVersion.reset();
  } else {
    m_channel->send(files);
  }
}

void ClientFileTransfer::handleConnected()
{
  LOG_VERBOSE("file connection is encrypted, waiting for hello");
}

void ClientFileTransfer::handleConnectionFailed(const Event &event)
{
  // this event does not free its data
  delete static_cast<IDataSocket::ConnectionFailedInfo *>(event.getData());
  fail();
}

void ClientFileTransfer::handleHello()
{
  std::string protocol;
  int16_t major = 0;
  int16_t minor = 0;
  if (!ProtocolUtil::readf(m_stream.get(), kMsgHello, &protocol, &major, &minor)) {
    fail();
    return;
  }

  using namespace deskflow::filetransfer;
  const auto reply = std::string(kHelloName) + kMsgHelloBackArgs;
  ProtocolUtil::writef(m_stream.get(), reply.c_str(), kVersion, 0, &m_token);
  m_token.clear();
  stopTimer();

  LOG_INFO("ready to send files to the server and receive them");

  // what we sent through the previous connection may not have arrived
  m_sentVersion.reset();
  m_events->removeHandlers(m_stream->getEventTarget());
  FileChannel::Config config;
  config.received = [this](const auto &paths, const auto &status) {
    offerReceivedFiles(*m_computer, *m_worker, paths, status);
  };
  config.closed = [this] {
    m_channel.reset();
    retryLater();
  };
  config.status = showStatus;
  config.maxSize = maxTransferSize();
  m_channel = std::make_unique<FileChannel>(m_events, *m_worker, std::move(m_stream), std::move(config));
}

void ClientFileTransfer::fail()
{
  LOG_WARN("cannot open the connection for files, trying again later");
  closeStream();
  retryLater();
}

void ClientFileTransfer::retryLater()
{
  stopTimer();
  startTimer(m_retryDelay, &ClientFileTransfer::request);
  m_retryDelay = std::min(m_retryDelay * 2, kMaxRetryDelay);
}

void ClientFileTransfer::closeStream()
{
  if (m_stream != nullptr) {
    m_events->removeHandlers(m_stream->getEventTarget());
    m_stream.reset();
  }
}

void ClientFileTransfer::startTimer(double seconds, void (ClientFileTransfer::*handler)())
{
  m_timer = m_events->newOneShotTimer(seconds, nullptr);
  m_events->addHandler(EventTypes::Timer, m_timer, [this, handler](const auto &) { (this->*handler)(); });
}

void ClientFileTransfer::stopTimer()
{
  if (m_timer != nullptr) {
    m_events->removeHandler(EventTypes::Timer, m_timer);
    m_events->deleteTimer(m_timer);
    m_timer = nullptr;
  }
}
