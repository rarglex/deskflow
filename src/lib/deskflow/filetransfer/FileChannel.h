/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileIO.h"
#include "deskflow/filetransfer/FileWorker.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

class IEventQueue;
namespace deskflow {
class IStream;
}

namespace deskflow::filetransfer {

//! Hello sent by a client that opens a connection for files
/*!
Takes the place of the protocol name, so it has to be 7 characters long too.
*/
inline constexpr auto kHelloName = "DFFiles";

inline constexpr int16_t kVersion = 1;

//! Most chunks that can be on their way without being confirmed
inline constexpr uint32_t kWindow = 8;

//! Copies files through a connection of its own
/*!
Uses a separate connection so a large file never delays the messages that move the mouse. Both ends
use this class. All the methods must be called from the event loop.

A copy goes like this:

- `FOFR%4i%s`: the sender offers a list of files, with an id for the copy.
- `FACC%4i`: the receiver has room for them and is ready.
- `FCHK%4i%s`: a piece of the file.
- `FACK%4i%4i`: how many pieces are on the disk of the receiver. The sender stops when it is
  kWindow pieces ahead.
- `FEOF%4i%s`: the file is complete, with its SHA-256.
- `FDON%4i`: the file arrived and is ready to paste.
- `FCAN%4i`: the sender gives up.
- `FREJ%4i`: the receiver gives up, or does not want the files.
*/
class FileChannel
{
public:
  using ReceivedHandler = std::function<void(const std::string &path)>;
  using ClosedHandler = std::function<void()>;

  //! Take over an open connection, after the hello
  /*!
  Files are refused unless \p received is set. \p closed is called once if the connection ends, and
  may delete this object.
  */
  FileChannel(
      IEventQueue *events, FileWorker &worker, std::unique_ptr<IStream> stream, ReceivedHandler received,
      ClosedHandler closed, const QString &receiveRoot = receivedFilesRoot()
  );
  FileChannel(FileChannel const &) = delete;
  FileChannel(FileChannel &&) = delete;
  ~FileChannel();

  FileChannel &operator=(FileChannel const &) = delete;
  FileChannel &operator=(FileChannel &&) = delete;

  //! Send a file, instead of the one being sent
  void send(const std::string &path);

  //! Stop sending
  void cancelSending();

  //! Stop receiving
  void cancelReceiving();

private:
  struct Outgoing
  {
    uint32_t id = 0;
    std::shared_ptr<OutgoingFile> file;
    uint32_t sent = 0;
    uint32_t confirmed = 0;
    bool accepted = false;
    bool reading = false;
    bool finished = false;
  };

  struct Incoming
  {
    uint32_t id = 0;
    std::shared_ptr<IncomingFile> file;
    uint64_t remaining = 0;
    uint32_t received = 0;
    uint32_t written = 0;
    bool ready = false;
    bool finishing = false;
  };

  void handleData();
  bool handleMessage(const uint8_t *code);
  bool handleOffer();
  bool handleChunk();
  bool handleEnd();
  void removeHandlers();
  void close();

  void readNextChunk();
  void discardIncoming();
  void rejectIncoming();

  IEventQueue *m_events;
  FileWorker &m_worker;
  std::unique_ptr<IStream> m_stream;
  ReceivedHandler m_received;
  ClosedHandler m_closed;
  QString m_receiveRoot;

  // tells the tasks that come back from the worker if this object still exists
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

  bool m_open = true;

  uint32_t m_lastId = 0;
  std::unique_ptr<Outgoing> m_outgoing;
  std::unique_ptr<Incoming> m_incoming;
};

} // namespace deskflow::filetransfer
