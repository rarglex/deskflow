/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/ServerFileTransfer.h"

#include "base/Log.h"
#include "common/Settings.h"
#include "deskflow/Computer.h"
#include "deskflow/filetransfer/PasteFiles.h"
#include "io/IStream.h"
#include "server/BaseClientProxy.h"

#include <QRandomGenerator>

using deskflow::filetransfer::FileChannel;
using deskflow::filetransfer::FileWorker;

namespace {

// seconds to open the connection after getting the token
constexpr double kTokenLifetime = 30.0;

} // namespace

ServerFileTransfer::ServerFileTransfer(
    IEventQueue *events, deskflow::Computer *computer, ClearClipboard clearClipboard, AcceptFiles acceptFiles
)
    : m_events(events),
      m_computer(computer),
      m_clearClipboard(std::move(clearClipboard)),
      m_acceptFiles(std::move(acceptFiles))
{
  if (!isAvailable()) {
    LOG_INFO("copying files is off, it needs TLS, client certificates and the setting core/fileClipboard");
  }
}

ServerFileTransfer::~ServerFileTransfer() = default;

bool ServerFileTransfer::isAvailable()
{
  return Settings::value(Settings::Core::FileClipboard).toBool() &&
         Settings::value(Settings::Security::TlsEnabled).toBool() &&
         Settings::value(Settings::Security::CheckPeers).toBool();
}

std::string ServerFileTransfer::createToken(const BaseClientProxy *client)
{
  if (!isAvailable()) {
    return {};
  }

  quint32 random[8];
  QRandomGenerator::system()->fillRange(random);
  auto &peer = m_peers[client];
  peer.token = QByteArray(reinterpret_cast<const char *>(random), sizeof(random)).toHex().toStdString();
  peer.tokenAge.reset();
  return peer.token;
}

bool ServerFileTransfer::adoptStream(const std::string &token, deskflow::IStream *stream)
{
  for (auto &entry : m_peers) {
    const auto *client = entry.first;
    auto &peer = entry.second;
    if (token.empty() || peer.token != token) {
      continue;
    }
    peer.token.clear();
    if (peer.tokenAge.getTime() > kTokenLifetime) {
      break;
    }

    if (m_worker == nullptr) {
      m_worker = std::make_unique<FileWorker>(m_events);

      // the oldest files are deleted once per run, before receiving any
      if (m_computer->canPasteFiles()) {
        deskflow::filetransfer::cleanReceivedFiles(*m_computer, *m_worker);
      }
    }
    LOG_INFO("client \"%s\" can receive files", client->getName().c_str());
    FileChannel::ReceivedHandler received;
    if (m_computer->canPasteFiles()) {
      received = [this, client](const auto &path) { handleReceived(client, path); };
    }
    peer.channel = std::make_unique<FileChannel>(
        m_events, *m_worker, std::unique_ptr<deskflow::IStream>(stream), std::move(received),
        [&peer] { peer.channel.reset(); }
    );
    peer.sentVersion.reset();
    peer.request = 0;
    return true;
  }
  LOG_WARN("refused a connection for files, it is not from a connected client");
  return false;
}

void ServerFileTransfer::removeClient(const BaseClientProxy *client)
{
  m_peers.erase(client);
}

void ServerFileTransfer::handleReceived(const BaseClientProxy *client, const std::string &path)
{
  if (!m_acceptFiles(client)) {
    LOG_INFO("not using the received file, something else was copied after it");
    return;
  }
  deskflow::filetransfer::offerReceivedFile(*m_computer, *m_worker, path);
}

void ServerFileTransfer::clipboardGrabbed(const BaseClientProxy *grabber)
{
  for (auto &[client, peer] : m_peers) {
    peer.sentVersion.reset();
    peer.request = 0;
    if (peer.channel != nullptr) {
      peer.channel->cancelSending();

      // the grabber stops its older files itself, and the ones we have now may already be the new ones
      if (client != grabber) {
        peer.channel->cancelReceiving();
      }
    }
  }
}

void ServerFileTransfer::sendTo(BaseClientProxy *client)
{
  const auto index = m_peers.find(client);
  if (index == m_peers.end() || index->second.channel == nullptr) {
    warnNotConnected(client);
    return;
  }

  // the mouse can come and go many times while we are still reading or sending the files
  auto &peer = index->second;
  if (peer.sentVersion == m_computer->getClipboardVersion()) {
    return;
  }

  // we are not told when something is copied twice in a row, so this may be the first notice
  peer.channel->cancelSending();

  // reading can change the version, if the application only had promised the data
  const auto files = m_computer->getClipboardFiles();
  peer.sentVersion = m_computer->getClipboardVersion();
  const auto request = ++m_lastRequest;
  peer.request = request;

  if (!files.empty()) {
    send(client, files);
    return;
  }

  if (auto reader = m_computer->getHiddenClipboardFilesReader()) {
    m_worker->run([this, &worker = *m_worker, reader = std::move(reader), client, request] {
      auto hiddenFiles = reader();
      worker.runInEventLoop([this, client, request, hiddenFiles = std::move(hiddenFiles)] {
        handleHiddenFiles(client, request, hiddenFiles);
      });
    });
  }
}

void ServerFileTransfer::handleHiddenFiles(
    BaseClientProxy *client, uint64_t request, const std::vector<std::string> &files
)
{
  // the client may be gone, or something else may have been copied
  const auto index = m_peers.find(client);
  if (index == m_peers.end() || index->second.channel == nullptr || index->second.request != request) {
    return;
  }

  // the application may have made good on its promise just now
  index->second.sentVersion = m_computer->getClipboardVersion();
  if (!files.empty()) {
    send(client, files);
  }
}

void ServerFileTransfer::send(BaseClientProxy *client, const std::vector<std::string> &files)
{
  m_clearClipboard(client);
  if (files.size() > 1) {
    LOG_WARN("not sending %zu copied items, only one file at a time is supported", files.size());
    return;
  }
  m_peers.at(client).channel->send(files.front());
}

void ServerFileTransfer::warnNotConnected(const BaseClientProxy *client)
{
  if (!isAvailable() || m_warnedVersion == m_computer->getClipboardVersion()) {
    return;
  }
  const auto files = m_computer->getClipboardFiles();
  m_warnedVersion = m_computer->getClipboardVersion();
  if (!files.empty()) {
    LOG_WARN("not sending the copied file, client \"%s\" cannot receive files now", client->getName().c_str());
  }
}
