/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/Stopwatch.h"
#include "deskflow/filetransfer/FileChannel.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class BaseClientProxy;
class IEventQueue;
namespace deskflow {
class Computer;
class IStream;
} // namespace deskflow

//! Sends the files copied on the server to the clients
/*!
Each client opens a second connection for files. To prove that it comes from the same client, it
has to send a token that we gave it through the first one.
*/
class ServerFileTransfer
{
public:
  using ClearClipboard = std::function<void(BaseClientProxy *client)>;

  //! \p clearClipboard is called before a client gets files, so it stops offering older things
  ServerFileTransfer(IEventQueue *events, const deskflow::Computer *computer, ClearClipboard clearClipboard);
  ~ServerFileTransfer();

  //! Test if files can be copied
  /*!
  Needs encryption and trusted clients, besides being enabled in the settings.
  */
  static bool isAvailable();

  //! Get a token for a client that wants to open its connection for files
  /*!
  Can be used only once, and soon. Empty if file transfer is not available.
  */
  std::string createToken(const BaseClientProxy *client);

  //! Take over a new connection if its token is right
  /*!
  Takes ownership of \p stream only if it returns true.
  */
  bool adoptStream(const std::string &token, deskflow::IStream *stream);

  //! Forget a client that is going away
  void removeClient(const BaseClientProxy *client);

  //! Something new was copied on any computer
  void clipboardGrabbed();

  //! Send the copied files to a client, if there are any it does not have
  /*!
  Also stops sending files that are not on the clipboard any more.
  */
  void sendTo(BaseClientProxy *client);

private:
  void handleHiddenFiles(BaseClientProxy *client, uint64_t request, const std::vector<std::string> &files);
  void send(BaseClientProxy *client, const std::vector<std::string> &files);
  void warnNotConnected(const BaseClientProxy *client);

  struct Peer
  {
    std::string token;
    Stopwatch tokenAge;
    std::unique_ptr<deskflow::filetransfer::FileChannel> channel;

    // version of the clipboard that was sent
    std::optional<uint64_t> sentVersion;

    // the last time the clipboard was read for this client, zero if it changed since
    uint64_t request = 0;
  };

  IEventQueue *m_events;
  const deskflow::Computer *m_computer;
  ClearClipboard m_clearClipboard;
  uint64_t m_lastRequest = 0;
  std::unique_ptr<deskflow::filetransfer::FileWorker> m_worker;
  std::map<const BaseClientProxy *, Peer> m_peers;

  // version of the clipboard that nobody could receive
  std::optional<uint64_t> m_warnedVersion;
};
