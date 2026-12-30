/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileChannel.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

class Event;
class EventQueueTimer;
class IDataSocket;
class IEventQueue;
class NetworkAddress;
namespace deskflow {
class Computer;
class IStream;
} // namespace deskflow

//! Exchanges copied files with the server
/*!
Opens a second connection to the server for files. If it cannot be opened, or is lost, the first
one is not affected and we try again later.
*/
class ClientFileTransfer
{
public:
  using CreateSocket = std::function<IDataSocket *()>;
  using RequestToken = std::function<void()>;
  using ClearClipboard = std::function<void()>;

  /*!
  \p createSocket makes an encrypted socket. \p requestToken asks the server for a token, which has
  to be given to connect(). \p clearClipboard makes the server stop offering older things.
  */
  ClientFileTransfer(
      IEventQueue *events, deskflow::Computer *computer, CreateSocket createSocket, RequestToken requestToken,
      ClearClipboard clearClipboard
  );
  ClientFileTransfer(ClientFileTransfer const &) = delete;
  ClientFileTransfer(ClientFileTransfer &&) = delete;
  ~ClientFileTransfer();

  ClientFileTransfer &operator=(ClientFileTransfer const &) = delete;
  ClientFileTransfer &operator=(ClientFileTransfer &&) = delete;

  //! The server says if it can copy files
  void setServerSupport(bool supported);

  //! Open the connection
  void connect(const NetworkAddress &address, const std::string &token);

  //! Close everything until the server says again that it can copy files
  void disconnect();

  //! Something else was copied on this computer
  void clipboardGrabbed();

  //! Send the copied files to the server, if there are any it does not have
  /*!
  Also stops sending files that are not on the clipboard any more. Must be called only while what is
  on the clipboard was copied on this computer.
  */
  void sendCopiedFiles();

private:
  bool isAvailable() const;
  void handleConnected();
  void handleConnectionFailed(const Event &event);
  void handleHello();
  void handleReceived(const std::string &path);
  void fail();
  void retryLater();
  void closeStream();
  void startTimer(double seconds, void (ClientFileTransfer::*handler)());
  void stopTimer();
  void request();

  IEventQueue *m_events;
  deskflow::Computer *m_computer;
  CreateSocket m_createSocket;
  RequestToken m_requestToken;
  ClearClipboard m_clearClipboard;
  std::unique_ptr<deskflow::filetransfer::FileWorker> m_worker;
  std::unique_ptr<deskflow::filetransfer::FileChannel> m_channel;

  // the connection before it becomes a channel
  std::unique_ptr<deskflow::IStream> m_stream;
  std::string m_token;

  // version of the clipboard that was sent, nothing if we were told that it changed since
  std::optional<uint64_t> m_sentVersion;

  EventQueueTimer *m_timer = nullptr;
  double m_retryDelay;
  bool m_supported = false;
};
