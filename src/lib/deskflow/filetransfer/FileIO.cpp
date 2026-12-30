/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileIO.h"

#include "base/Log.h"
#include "deskflow/filetransfer/ScopedUserIdentity.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QHash>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>

#if defined(Q_OS_WIN)
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <ShlObj.h>
#endif

#include <algorithm>

namespace deskflow::filetransfer {

namespace {

const auto kPartialName = QStringLiteral(".deskflow-incoming.part");

// disk space that must be left after receiving a file
constexpr uint64_t kSpareDiskSpace = 100 * 1024 * 1024;

constexpr int kMaxAgeSeconds = 24 * 60 * 60;

#if defined(Q_OS_WIN)
// longest path that every application can open
constexpr qsizetype kMaxPathLength = MAX_PATH - 1;

// a name like FILENAME.TXT
constexpr qsizetype kShortNameLength = 12;

// a number like " (12345)"
constexpr qsizetype kNumberLength = 8;
#endif

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
constexpr bool kIgnoresCase = true;
#else
constexpr bool kIgnoresCase = false;
#endif

bool makePrivate([[maybe_unused]] const QString &directory)
{
#if defined(Q_OS_WIN)
  // only the user can read what is below their local application data
  return true;
#else
  return QFile::setPermissions(directory, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
#endif
}

bool createPrivateFile(QFile &file)
{
  constexpr auto mode = QIODevice::WriteOnly | QIODevice::NewOnly;
#if defined(Q_OS_WIN)
  // with permissions, Qt would make the account of the process the owner and not the user
  return file.open(mode);
#else
  return file.open(mode, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
#endif
}

bool renamePart(QFile &file, const QString &path)
{
#if defined(Q_OS_WIN)
  // an antivirus can have the file open for a moment after it is written
  for (int i = 0; i < 20; ++i) {
    if (QDir().rename(file.fileName(), path)) {
      return true;
    }
    if (QFileInfo::exists(path)) {
      return false;
    }
    Sleep(50);
  }
#endif
  // fails if there is something with that name already
  return file.rename(path);
}

const QRegularExpression &directoryNamePattern()
{
  static const QRegularExpression pattern(QStringLiteral("^[0-9a-f]{32}$"));
  return pattern;
}

QString randomDirectoryName()
{
  quint32 random[4];
  QRandomGenerator::system()->fillRange(random);
  return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(random), sizeof(random)).toHex());
}

std::string toStdString(const QByteArray &data)
{
  return {data.constData(), static_cast<size_t>(data.size())};
}

} // namespace

//
// OutgoingCopy
//

std::optional<TransferError> OutgoingCopy::open(const std::vector<std::string> &paths, uint64_t maxSize)
{
  // the permissions of the user apply, not the ones of the service we may be running as
  const ScopedUserIdentity identity;
  if (!identity.isValid()) {
    LOG_WARN("cannot read the copied files on behalf of the user");
    return TransferError::CannotRead;
  }

  for (const auto &path : paths) {
    if (const auto error = add(QFileInfo(QDir::cleanPath(QString::fromStdString(path))), kNoParent, maxSize)) {
      return error;
    }
  }

  while (!m_pending.empty()) {
    const auto [path, index] = std::move(m_pending.front());
    m_pending.pop_front();

    // a directory that we cannot read looks empty
    if (!QFileInfo(path).isReadable()) {
      LOG_WARN("cannot read a copied directory");
      return TransferError::CannotRead;
    }
    QDirIterator iterator(path, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    while (iterator.hasNext()) {
      iterator.next();
      if (const auto error = add(iterator.fileInfo(), index, maxSize)) {
        return error;
      }
    }
  }

  if (m_entries.empty() || encodeManifest(m_entries).size() > kMaxManifestSize) {
    return m_entries.empty() ? TransferError::CannotRead : TransferError::TooManyFiles;
  }
  return std::nullopt;
}

std::optional<TransferError> OutgoingCopy::add(const QFileInfo &info, uint32_t parent, uint64_t maxSize)
{
  if (m_cancelled) {
    return TransferError::Replaced;
  }

  const bool isLink = info.isSymbolicLink() || info.isJunction();
  if (!isLink && !info.exists()) {
    LOG_WARN("a copied item does not exist any more");
    return TransferError::CannotRead;
  }
  if (isLink || (!info.isDir() && !info.isFile())) {
    LOG_DEBUG("leaving out an item that is not a regular file or a directory");
    ++m_skipped;
    return std::nullopt;
  }
  if (m_entries.size() == kMaxManifestEntries) {
    LOG_WARN("not sending the copied files, there are more than %u", kMaxManifestEntries);
    return TransferError::TooManyFiles;
  }

  FileEntry entry;
  entry.name = info.fileName().toStdString();
  entry.parent = parent;
  entry.directory = info.isDir();
  if (entry.name.empty()) {
    // a whole disk
    return TransferError::NameNotAllowed;
  }
  if (entry.directory) {
    m_pending.emplace_back(info.filePath(), static_cast<uint32_t>(m_entries.size()));
  } else {
    entry.size = static_cast<uint64_t>(info.size());
    if (entry.size > maxSize || m_totalSize > maxSize - entry.size) {
      LOG_WARN("not sending the copied files, they are larger than the limit");
      return TransferError::TooLarge;
    }
    m_totalSize += entry.size;
    m_files.push_back({info.filePath(), entry.size});
  }
  m_entries.push_back(std::move(entry));
  return std::nullopt;
}

bool OutgoingCopy::openNext()
{
  const ScopedUserIdentity identity;
  if (!identity.isValid()) {
    LOG_WARN("cannot read the copied file on behalf of the user");
    return false;
  }

  // it may have become something else since open()
  const auto &file = m_files[m_next];
  const QFileInfo info(file.path);
  if (info.isSymbolicLink() || info.isJunction() || !info.isFile()) {
    LOG_WARN("a copied file is not there any more");
    return false;
  }
  m_file = std::make_unique<QFile>(file.path);
  if (!m_file->open(QIODevice::ReadOnly)) {
    LOG_WARN("cannot open a copied file: %s", qPrintable(m_file->errorString()));
    return false;
  }
  if (static_cast<uint64_t>(m_file->size()) != file.size) {
    LOG_WARN("a copied file changed before it was read");
    return false;
  }
  m_remaining = file.size;
  m_hash.reset();
  return true;
}

std::optional<OutgoingCopy::Piece> OutgoingCopy::read()
{
  if (m_file == nullptr && !openNext()) {
    return std::nullopt;
  }

  if (m_remaining == 0) {
    if (static_cast<uint64_t>(m_file->size()) != m_files[m_next].size) {
      LOG_WARN("a copied file changed while it was being read");
      return std::nullopt;
    }
    m_file.reset();
    ++m_next;
    return Piece{true, toStdString(m_hash.result())};
  }

  const auto wanted = std::min<uint64_t>(m_remaining, kChunkSize);
  const QByteArray data = m_file->read(static_cast<qint64>(wanted));
  if (static_cast<uint64_t>(data.size()) != wanted) {
    LOG_WARN("cannot read a copied file, or it is shorter than it was");
    return std::nullopt;
  }
  m_remaining -= wanted;
  m_hash.addData(data);
  return Piece{false, toStdString(data)};
}

//
// IncomingCopy
//

IncomingCopy::~IncomingCopy()
{
  discard();
}

std::optional<TransferError> IncomingCopy::open(const QString &requestedRoot, const std::vector<FileEntry> &entries)
{
  // finding it needs the identity of the service
  const auto root = requestedRoot.isEmpty() ? receivedFilesRoot() : requestedRoot;

  // the files must belong to the user, not to the service we may be running as
  const ScopedUserIdentity identity;
  if (!identity.isValid() || root.isEmpty() || !QDir().mkpath(root) || !makePrivate(root)) {
    LOG_WARN("cannot create the directory for received files");
    return TransferError::CannotWrite;
  }

  uint64_t totalSize = kSpareDiskSpace;
  for (const auto &entry : entries) {
    totalSize += entry.size;
  }
  const QStorageInfo storage(root);
  if (!storage.isValid() || storage.bytesAvailable() < 0 ||
      static_cast<uint64_t>(storage.bytesAvailable()) < totalSize) {
    LOG_WARN("not enough disk space to receive the files");
    return TransferError::NoDiskSpace;
  }

  const auto directory = QStringLiteral("%1/%2").arg(root, randomDirectoryName());
  m_directory = directory;
  const bool namesOk = choosePaths(entries);
  m_directory.clear();
  if (!namesOk) {
    LOG_WARN("refused the files, a name is not allowed or a path is too long");
    return TransferError::NameNotAllowed;
  }

  // mkdir() fails if the directory exists, so this one is always new
  if (!QDir().mkdir(directory)) {
    LOG_WARN("cannot create the directory for the received files");
    return TransferError::CannotWrite;
  }
  m_directory = directory;
  if (!makePrivate(m_directory)) {
    return TransferError::CannotWrite;
  }
  for (const auto &path : m_directories) {
    if (!QDir().mkdir(path)) {
      LOG_WARN("cannot create a received directory");
      return TransferError::CannotWrite;
    }
  }
  return std::nullopt;
}

bool IncomingCopy::choosePaths(const std::vector<FileEntry> &entries)
{
  // the next number for each name that is taken
  QHash<QString, int> taken;
  const auto key = [](const QString &path) { return kIgnoresCase ? path.toCaseFolded() : path; };
  taken.insert(key(QStringLiteral("%1/%2").arg(m_directory, kPartialName)), 2);

  std::vector<QString> paths;
  paths.reserve(entries.size());
  for (const auto &entry : entries) {
    auto safeName = safeFileName(entry.name);
    if (!safeName.has_value()) {
      return false;
    }
    const auto &parent = entry.parent == kNoParent ? m_directory : paths[entry.parent];
#if defined(Q_OS_WIN)
    // Windows wants room for a short name below each directory
    const auto maxLength = kMaxPathLength - parent.size() - 1 - (entry.directory ? kShortNameLength : 0);
    if (maxLength < kShortNameLength) {
      return false;
    }
    safeName = windowsFileName(*safeName, maxLength);
#endif

    auto path = QStringLiteral("%1/%2").arg(parent, *safeName);
    const auto original = key(path);
    while (taken.contains(key(path))) {
      const auto number = taken[original]++;
#if defined(Q_OS_WIN)
      safeName = windowsFileName(*safeName, maxLength - kNumberLength);
#endif
      path = QStringLiteral("%1/%2").arg(parent, numberedFileName(*safeName, number));
    }
    taken.insert(key(path), 2);

    if (entry.parent == kNoParent) {
      m_topPaths.push_back(path);
    }
    if (entry.directory) {
      m_directories.push_back(path);
    } else {
      m_files.push_back({path, entry.size});
    }
    paths.push_back(std::move(path));
  }
  return true;
}

bool IncomingCopy::createPart()
{
  if (m_directory.isEmpty() || m_next >= m_files.size()) {
    return false;
  }
  const ScopedUserIdentity identity;
  m_file = std::make_unique<QFile>(QStringLiteral("%1/%2").arg(m_directory, kPartialName));
  if (!identity.isValid() || !createPrivateFile(*m_file)) {
    LOG_WARN("cannot create a received file: %s", qPrintable(m_file->errorString()));
    m_file.reset();
    return false;
  }
  m_remaining = m_files[m_next].size;
  m_hash.reset();
  return true;
}

bool IncomingCopy::write(const std::string &data)
{
  if ((m_file == nullptr && !createPart()) || data.size() > m_remaining) {
    return false;
  }
  if (m_file->write(data.data(), static_cast<qint64>(data.size())) != static_cast<qint64>(data.size())) {
    LOG_WARN("cannot write the received file: %s", qPrintable(m_file->errorString()));
    return false;
  }
  m_hash.addData(QByteArrayView(data.data(), static_cast<qsizetype>(data.size())));
  m_remaining -= data.size();
  return true;
}

std::optional<TransferError> IncomingCopy::endFile(const std::string &digest)
{
  // nothing was written if it is empty
  if ((m_file == nullptr && !createPart()) || m_remaining != 0) {
    return TransferError::CannotWrite;
  }
  if (toStdString(m_hash.result()) != digest) {
    LOG_WARN("a received file is damaged, its SHA-256 does not match");
    return TransferError::Damaged;
  }
  if (!m_file->flush()) {
    LOG_WARN("cannot write the received file: %s", qPrintable(m_file->errorString()));
    return TransferError::CannotWrite;
  }
  m_file->close();

  const ScopedUserIdentity identity;
  if (!identity.isValid() || !renamePart(*m_file, m_files[m_next].path)) {
    LOG_WARN("cannot rename a received file: %s", qPrintable(m_file->errorString()));
    return TransferError::CannotWrite;
  }
  m_file.reset();
  ++m_next;
  return std::nullopt;
}

std::vector<std::string> IncomingCopy::finish()
{
  if (m_directory.isEmpty() || m_file != nullptr || m_next != m_files.size()) {
    return {};
  }
  m_directory.clear();

  std::vector<std::string> paths;
  for (const auto &path : m_topPaths) {
    paths.push_back(path.toStdString());
  }
  return paths;
}

void IncomingCopy::discard()
{
  if (m_directory.isEmpty()) {
    return;
  }

  // closes it, or it could not be deleted on Windows
  m_file.reset();

  // without the user, what is left is deleted when it is old
  if (const ScopedUserIdentity identity; identity.isValid()) {
    QDir(m_directory).removeRecursively();
  }
  m_directory.clear();
}

//
// Received files directory
//

QString receivedFilesRoot()
{
#if defined(Q_OS_WIN)
  // QStandardPaths would give the one of the service
  std::optional<UserToken> token;
  if (UserToken::isNeeded() && token.emplace().get() == nullptr) {
    return {};
  }
  QString root;
  PWSTR path = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, token.has_value() ? token->get() : nullptr, &path))) {
    root = QStringLiteral("%1/Deskflow/received").arg(QDir::fromNativeSeparators(QString::fromWCharArray(path)));
  }
  CoTaskMemFree(path);
  return root;
#else
  // inside a Flatpak this is below ~/.var/app, where the file manager of the host can see it too
  return QStringLiteral("%1/deskflow/received")
      .arg(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation));
#endif
}

void removeOldReceivedFiles(const QString &root, const std::vector<std::string> &inUse)
{
  const ScopedUserIdentity identity;
  if (!identity.isValid() || root.isEmpty()) {
    return;
  }

  const auto oldest = QDateTime::currentDateTimeUtc().addSecs(-kMaxAgeSeconds);
  const auto directories = QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
  for (const auto &info : directories) {
    const auto name = info.fileName().toStdString();
    const bool used =
        std::ranges::any_of(inUse, [&name](const auto &path) { return path.find(name) != std::string::npos; });
    if (!used && directoryNamePattern().match(info.fileName()).hasMatch() && info.lastModified() < oldest) {
      LOG_DEBUG("removing old received file");
      QDir(info.filePath()).removeRecursively();
    }
  }
}

void removeReceivedFiles(const std::vector<std::string> &paths)
{
  const ScopedUserIdentity identity;
  if (!identity.isValid() || paths.empty()) {
    return;
  }

  // all of them are in the directory of the copy
  const auto directory = QFileInfo(QString::fromStdString(paths.front())).dir();
  if (directoryNamePattern().match(directory.dirName()).hasMatch()) {
    QDir(directory).removeRecursively();
  }
}

} // namespace deskflow::filetransfer
