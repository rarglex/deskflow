/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/Stopwatch.h"
#include "deskflow/filetransfer/FileChannel.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>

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
  ServerFileTransfer(IEventQueue *events, const deskflow::Computer *computer);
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
  Also stops sending files that are not on the clipboard any more.  Returns true if files were
  copied, so the client must not go on offering what was copied before.
  */
  bool sendTo(const BaseClientProxy *client);

private:
  struct Peer
  {
    std::string token;
    Stopwatch tokenAge;
    std::unique_ptr<deskflow::filetransfer::FileChannel> channel;

    // version of the clipboard that was sent
    std::optional<uint64_t> sentVersion;
  };

  IEventQueue *m_events;
  const deskflow::Computer *m_computer;
  std::unique_ptr<deskflow::filetransfer::FileWorker> m_worker;
  std::map<const BaseClientProxy *, Peer> m_peers;
};
