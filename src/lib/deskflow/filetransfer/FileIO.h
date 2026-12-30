/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/Enums.h"
#include "deskflow/filetransfer/FileManifest.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QString>

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace deskflow::filetransfer {

//! Largest piece of a file sent in one message
inline constexpr uint32_t kChunkSize = 64 * 1024;

using TransferError = deskflow::core::FileTransferError;

//! Files and directories being sent
/*!
All the methods but cancel() block on the disk, so they must be called from the worker thread.
*/
class OutgoingCopy
{
public:
  //! What goes in one message
  struct Piece
  {
    // the end of a file, whose data is the SHA-256 of all that was read from it
    bool end = false;
    std::string data;
  };

  //! Find everything that has to be sent
  /*!
  Goes into the directories. What is not a regular file or a directory is left out, so symbolic
  links are never followed. Returns the reason if it cannot be sent.
  */
  std::optional<TransferError> open(const std::vector<std::string> &paths, uint64_t maxSize);

  //! Read what goes next
  /*!
  Returns nothing on error, including a file changing size since open(). Must not be called if
  everything was read.
  */
  std::optional<Piece> read();

  //! Test if everything has been read
  bool isFinished() const
  {
    return m_next == m_files.size();
  }

  //! Make open() return soon, can be called from any thread
  void cancel()
  {
    m_cancelled = true;
  }

  const std::vector<FileEntry> &entries() const
  {
    return m_entries;
  }

  uint32_t fileCount() const
  {
    return static_cast<uint32_t>(m_files.size());
  }

  uint64_t totalSize() const
  {
    return m_totalSize;
  }

  //! How many items were left out
  uint32_t skipped() const
  {
    return m_skipped;
  }

private:
  struct File
  {
    QString path;
    uint64_t size = 0;
  };

  std::optional<TransferError> add(const QFileInfo &info, uint32_t parent, uint64_t maxSize);
  bool openNext();

  std::vector<FileEntry> m_entries;
  std::vector<File> m_files;
  uint64_t m_totalSize = 0;
  uint32_t m_skipped = 0;
  std::atomic<bool> m_cancelled = false;

  // directories whose content is not in the list yet
  std::deque<std::pair<QString, uint32_t>> m_pending;

  // the file being read
  size_t m_next = 0;
  std::unique_ptr<QFile> m_file;
  QCryptographicHash m_hash{QCryptographicHash::Sha256};
  uint64_t m_remaining = 0;
};

//! Files and directories being received
/*!
Everything goes into a new directory. Each file has a temporary name until it is complete and
verified. If the copy does not finish, all of it is deleted. All the methods block on the disk, so
they must be called from the worker thread.
*/
class IncomingCopy
{
public:
  IncomingCopy() = default;
  IncomingCopy(IncomingCopy const &) = delete;
  IncomingCopy(IncomingCopy &&) = delete;
  ~IncomingCopy();

  IncomingCopy &operator=(IncomingCopy const &) = delete;
  IncomingCopy &operator=(IncomingCopy &&) = delete;

  //! Check the names, the disk space, and create the directories
  /*!
  The files can get slightly different names, if the system does not allow the ones they have. An
  empty \p requestedRoot means receivedFilesRoot(). Returns the reason if it cannot be received.
  */
  std::optional<TransferError> open(const QString &requestedRoot, const std::vector<FileEntry> &entries);

  //! Add data to the current file
  bool write(const std::string &data);

  //! Verify the current file, give it its real name and go on with the next one
  std::optional<TransferError> endFile(const std::string &digest);

  //! Paths of what was copied, without what is inside the directories
  /*!
  Empty if something is missing. After this it is not deleted any more.
  */
  std::vector<std::string> finish();

  //! Delete everything if it is not finished
  void discard();

private:
  struct File
  {
    QString path;
    uint64_t size = 0;
  };

  bool choosePaths(const std::vector<FileEntry> &entries);
  bool createPart();

  // empty if there is nothing to delete
  QString m_directory;

  std::vector<QString> m_directories;
  std::vector<File> m_files;
  std::vector<QString> m_topPaths;

  // the file being written
  size_t m_next = 0;
  std::unique_ptr<QFile> m_file;
  QCryptographicHash m_hash{QCryptographicHash::Sha256};
  uint64_t m_remaining = 0;
};

//! Directory where received files are stored
/*!
It belongs to the logged in user, also when we run as a service. Empty if there is no user.
*/
QString receivedFilesRoot();

//! Delete received files older than a day
/*!
Only touches directories created by IncomingCopy, and not the ones of the files in \p inUse.
*/
void removeOldReceivedFiles(const QString &root, const std::vector<std::string> &inUse = {});

//! Delete what IncomingCopy::finish() returned
void removeReceivedFiles(const std::vector<std::string> &paths);

} // namespace deskflow::filetransfer
