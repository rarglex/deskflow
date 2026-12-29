/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/ServerFileTransfer.h"

#include "base/Log.h"
#include "common/Settings.h"
#include "deskflow/Computer.h"
#include "io/IStream.h"
#include "server/BaseClientProxy.h"

#include <QRandomGenerator>

using deskflow::filetransfer::FileChannel;
using deskflow::filetransfer::FileWorker;

namespace {

// seconds to open the connection after getting the token
constexpr double kTokenLifetime = 30.0;

} // namespace

ServerFileTransfer::ServerFileTransfer(IEventQueue *events, const deskflow::Computer *computer)
    : m_events(events),
      m_computer(computer)
{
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
    }
    LOG_INFO("client \"%s\" can receive files", client->getName().c_str());
    peer.channel = std::make_unique<FileChannel>(
        m_events, *m_worker, std::unique_ptr<deskflow::IStream>(stream), nullptr, [&peer] { peer.channel.reset(); }
    );
    peer.sentVersion.reset();
    return true;
  }
  LOG_WARN("refused a connection for files, it is not from a connected client");
  return false;
}

void ServerFileTransfer::removeClient(const BaseClientProxy *client)
{
  m_peers.erase(client);
}

void ServerFileTransfer::clipboardGrabbed()
{
  for (auto &[_, peer] : m_peers) {
    peer.sentVersion.reset();
    if (peer.channel != nullptr) {
      peer.channel->cancelSending();
    }
  }
}

bool ServerFileTransfer::sendTo(const BaseClientProxy *client)
{
  const auto index = m_peers.find(client);
  if (index == m_peers.end() || index->second.channel == nullptr) {
    return false;
  }
  auto &peer = index->second;
  if (peer.sentVersion == m_computer->getClipboardVersion()) {
    return false;
  }

  // we are not told when something is copied twice in a row, so this may be the first notice
  peer.channel->cancelSending();

  // reading can change the version, if the application only had promised the data
  const auto files = m_computer->getClipboardFiles();
  peer.sentVersion = m_computer->getClipboardVersion();

  if (files.empty()) {
    return false;
  }
  if (files.size() > 1) {
    LOG_WARN("not sending %zu copied items, only one file at a time is supported", files.size());
    return true;
  }
  peer.channel->send(files.front());
  return true;
}
