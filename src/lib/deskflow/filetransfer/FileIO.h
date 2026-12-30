/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QString>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace deskflow::filetransfer {

//! Most bytes accepted in one copy
inline constexpr uint64_t kMaxTransferSize = 10 * 1024 * 1024;

//! Largest piece of a file sent in one message
inline constexpr uint32_t kChunkSize = 64 * 1024;

//! A local file being sent
/*!
All the methods block on the disk, so they must be called from the worker thread.
*/
class OutgoingFile
{
public:
  //! Open a file for reading
  /*!
  Fails if it is not a regular file, or is too large. Symbolic links are not followed.
  */
  bool open(const QString &path);

  //! Read the next piece
  /*!
  Returns nothing on error, including the file changing size since it was opened.
  */
  std::optional<std::string> readChunk();

  //! Test if everything has been read
  bool isFinished() const
  {
    return m_remaining == 0;
  }

  //! SHA-256 of everything that was read
  std::string digest() const;

  uint64_t size() const
  {
    return m_size;
  }

  //! Name without the path, UTF-8
  const std::string &name() const
  {
    return m_name;
  }

private:
  std::unique_ptr<QFile> m_file;
  QCryptographicHash m_hash{QCryptographicHash::Sha256};
  std::string m_name;
  uint64_t m_size = 0;
  uint64_t m_remaining = 0;
};

//! A file being received
/*!
Writes to a temporary name in a new directory, and gives the file its real name only once it is
complete and verified. Anything unfinished is deleted. All the methods block on the disk, so they
must be called from the worker thread.
*/
class IncomingFile
{
public:
  IncomingFile() = default;
  IncomingFile(IncomingFile const &) = delete;
  IncomingFile(IncomingFile &&) = delete;
  ~IncomingFile();

  IncomingFile &operator=(IncomingFile const &) = delete;
  IncomingFile &operator=(IncomingFile &&) = delete;

  //! Create the file below \p requestedRoot
  /*!
  \p name must come from safeFileName(). The file can get a slightly different one, if the system
  does not allow it. An empty \p requestedRoot means receivedFilesRoot().
  */
  bool open(const QString &requestedRoot, const QString &name, uint64_t size);

  bool write(const std::string &data);

  //! Verify the file and give it its real name
  /*!
  Returns the path, or nothing if the content is not the one with the given SHA-256.
  */
  std::optional<QString> finish(const std::string &digest);

  //! Delete the file if it is not finished
  void discard();

private:
  QString m_directory;
  QString m_name;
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
Only touches directories created by IncomingFile, and not the ones of the files in \p inUse.
*/
void removeOldReceivedFiles(const QString &root, const std::vector<std::string> &inUse = {});

} // namespace deskflow::filetransfer
