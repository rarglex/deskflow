/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/Stopwatch.h"
#include "common/FileTransferStatus.h"
#include "deskflow/filetransfer/FileIO.h"
#include "deskflow/filetransfer/FileWorker.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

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

//! Both computers must have the same one
inline constexpr int16_t kVersion = 2;

//! Most data that can be on its way without being confirmed
/*!
More would be faster only on slow connections, and make the mouse wait behind it.
*/
inline constexpr uint32_t kWindowBytes = 8 * kChunkSize;

//! Most messages with data that can be on their way without being confirmed
inline constexpr uint32_t kWindowMessages = 256;

using TransferStatus = deskflow::core::FileTransferStatus;

//! Copies files through a connection of its own
/*!
Uses a separate connection so a large file never delays the messages that move the mouse. Both ends
use this class. All the methods must be called from the event loop.

A copy goes like this:

- `FOFR%4i%s`: the sender offers a list of files and directories, with an id for the copy.
- `FACC%4i`: the receiver has room for them and is ready.
- `FCHK%4i%s`: a piece of the current file. The first one is the first of the list.
- `FEOF%4i%s`: the file is complete, with its SHA-256. The next one follows.
- `FACK%4i%4i`: how many of the two messages above were handled by the receiver. The sender stops
  when it is too far ahead.
- `FEND%4i`: that was all.
- `FDON%4i`: everything arrived and is ready to paste.
- `FCAN%4i%1i`: the sender gives up, or could not even offer the files. Has the reason.
- `FREJ%4i%1i`: the receiver gives up, or does not want the files. Has the reason.
*/
class FileChannel
{
public:
  struct Config
  {
    //! Called with the paths of the files that arrived
    /*!
    Has to report that they are ready to paste, with the given status. Files are refused if not set.
    */
    std::function<void(const std::vector<std::string> &paths, const TransferStatus &status)> received;

    //! Called once if the connection ends, may delete the channel
    std::function<void()> closed;

    //! Called when there is something to tell the user, can be empty
    std::function<void(const TransferStatus &status)> status;

    //! Most bytes to send or accept in one copy
    uint64_t maxSize = 0;

    //! Where to put received files, empty for the usual place
    QString receiveRoot;
  };

  //! Take over an open connection, after the hello
  FileChannel(IEventQueue *events, FileWorker &worker, std::unique_ptr<IStream> stream, Config config);
  FileChannel(FileChannel const &) = delete;
  FileChannel(FileChannel &&) = delete;
  ~FileChannel();

  FileChannel &operator=(FileChannel const &) = delete;
  FileChannel &operator=(FileChannel &&) = delete;

  //! Send files and directories, instead of the ones being sent
  void send(const std::vector<std::string> &paths);

  //! Stop sending
  void cancelSending(TransferError reason = TransferError::Replaced);

  //! Stop receiving
  void cancelReceiving(TransferError reason = TransferError::Replaced);

private:
  //! Data on its way that was not confirmed yet
  struct Window
  {
    std::deque<uint32_t> sizes;
    uint32_t bytes = 0;

    // messages since the beginning
    uint32_t count = 0;

    bool isFull() const
    {
      return bytes >= kWindowBytes || sizes.size() >= kWindowMessages;
    }

    void add(uint32_t size);
    uint32_t removeFirst();
  };

  struct Outgoing
  {
    uint32_t id = 0;
    std::shared_ptr<OutgoingCopy> copy;
    TransferStatus status;
    Stopwatch sinceStatus;
    Window window;
    bool accepted = false;
    bool reading = false;
    bool finished = false;
  };

  struct Incoming
  {
    uint32_t id = 0;
    std::shared_ptr<IncomingCopy> copy;
    TransferStatus status;
    Stopwatch sinceStatus;
    Window window;

    // what is missing of each file
    std::deque<uint64_t> remaining;

    bool ready = false;
    bool finishing = false;
  };

  void handleData();
  bool handleMessage(const uint8_t *code);
  bool handleOffer();
  bool handleChunk();
  bool handleEndOfFile();
  bool handleEnd();
  bool handleConfirmation();
  void removeHandlers();
  void close();

  void readNext();
  void failSending(TransferError reason);
  void write(std::function<std::optional<TransferError>(IncomingCopy &)> task);
  void discardIncoming();
  void rejectIncoming(TransferError reason);
  void reportFailure(TransferStatus status, TransferError reason) const;
  void report(const TransferStatus &status) const;

  IEventQueue *m_events;
  FileWorker &m_worker;
  std::unique_ptr<IStream> m_stream;
  Config m_config;

  // tells the tasks that come back from the worker if this object still exists
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

  bool m_open = true;

  uint32_t m_lastId = 0;
  std::unique_ptr<Outgoing> m_outgoing;
  std::unique_ptr<Incoming> m_incoming;
};

} // namespace deskflow::filetransfer
