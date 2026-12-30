/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileIO.h"

#include "base/Log.h"
#include "deskflow/filetransfer/FileManifest.h"
#include "deskflow/filetransfer/ScopedUserIdentity.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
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
// OutgoingFile
//

bool OutgoingFile::open(const QString &path)
{
  // the permissions of the user apply, not the ones of the service we may be running as
  const ScopedUserIdentity identity;
  if (!identity.isValid()) {
    LOG_WARN("cannot read the copied file on behalf of the user");
    return false;
  }

  const QFileInfo info(path);
  if (info.isSymbolicLink() || info.isJunction() || !info.isFile()) {
    LOG_WARN("the copied item is not a regular file");
    return false;
  }

  m_file = std::make_unique<QFile>(path);
  if (!m_file->open(QIODevice::ReadOnly)) {
    LOG_WARN("cannot open the copied file: %s", qPrintable(m_file->errorString()));
    return false;
  }

  m_size = static_cast<uint64_t>(m_file->size());
  if (m_size > kMaxTransferSize) {
    LOG_WARN("the copied file is too large: %llu bytes", static_cast<unsigned long long>(m_size));
    return false;
  }

  m_remaining = m_size;
  m_name = info.fileName().toStdString();
  return true;
}

std::optional<std::string> OutgoingFile::readChunk()
{
  const auto wanted = std::min<uint64_t>(m_remaining, kChunkSize);
  const QByteArray data = m_file->read(static_cast<qint64>(wanted));
  if (static_cast<uint64_t>(data.size()) != wanted) {
    LOG_WARN("cannot read the copied file, or it is shorter than it was");
    return std::nullopt;
  }
  m_remaining -= wanted;
  if (m_remaining == 0 && static_cast<uint64_t>(m_file->size()) != m_size) {
    LOG_WARN("the copied file changed while it was being read");
    return std::nullopt;
  }
  m_hash.addData(data);
  return toStdString(data);
}

std::string OutgoingFile::digest() const
{
  return toStdString(m_hash.result());
}

//
// IncomingFile
//

IncomingFile::~IncomingFile()
{
  discard();
}

bool IncomingFile::open(const QString &requestedRoot, const QString &name, uint64_t size)
{
  // finding it needs the identity of the service
  const auto root = requestedRoot.isEmpty() ? receivedFilesRoot() : requestedRoot;

  // the file must belong to the user, not to the service we may be running as
  const ScopedUserIdentity identity;
  if (!identity.isValid() || root.isEmpty() || !QDir().mkpath(root) || !makePrivate(root)) {
    LOG_WARN("cannot create the directory for received files");
    return false;
  }

  const QStorageInfo storage(root);
  if (!storage.isValid() || storage.bytesAvailable() < 0 ||
      static_cast<uint64_t>(storage.bytesAvailable()) < size + kSpareDiskSpace) {
    LOG_WARN("not enough disk space to receive the file");
    return false;
  }

  // mkdir() fails if the directory exists, so this one is always new
  const auto directory = QStringLiteral("%1/%2").arg(root, randomDirectoryName());
  if (!QDir().mkdir(directory)) {
    LOG_WARN("cannot create the directory for the received file");
    return false;
  }
  m_directory = directory;
#if defined(Q_OS_WIN)
  m_name = windowsFileName(name, kMaxPathLength - m_directory.size() - 1);
#else
  m_name = name;
#endif
  m_remaining = size;

  m_file = std::make_unique<QFile>(QStringLiteral("%1/%2").arg(m_directory, kPartialName));
  if (!makePrivate(m_directory) || !createPrivateFile(*m_file)) {
    LOG_WARN("cannot create the received file");
    m_file.reset();
    QDir().rmdir(m_directory);
    m_directory.clear();
    return false;
  }
  return true;
}

bool IncomingFile::write(const std::string &data)
{
  if (m_file == nullptr || data.size() > m_remaining) {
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

std::optional<QString> IncomingFile::finish(const std::string &digest)
{
  if (m_file == nullptr || m_remaining != 0) {
    return std::nullopt;
  }
  if (toStdString(m_hash.result()) != digest) {
    LOG_WARN("the received file is damaged, its SHA-256 does not match");
    return std::nullopt;
  }
  if (!m_file->flush()) {
    LOG_WARN("cannot write the received file: %s", qPrintable(m_file->errorString()));
    return std::nullopt;
  }
  m_file->close();

  const ScopedUserIdentity identity;
  if (!identity.isValid()) {
    return std::nullopt;
  }

  // fails if there is something with that name already
  const auto path = QStringLiteral("%1/%2").arg(m_directory, m_name);
  if (!m_file->rename(path)) {
    LOG_WARN("cannot rename the received file: %s", qPrintable(m_file->errorString()));
    return std::nullopt;
  }
  m_file.reset();
  m_directory.clear();
  return path;
}

void IncomingFile::discard()
{
  if (m_directory.isEmpty()) {
    return;
  }
  if (m_file != nullptr) {
    m_file->close();
  }

  // without the user, what is left is deleted when it is old
  if (const ScopedUserIdentity identity; identity.isValid()) {
    if (m_file != nullptr) {
      m_file->remove();
    }
    QDir().rmdir(m_directory);
  }
  m_file.reset();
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

  static const QRegularExpression ourName(QStringLiteral("^[0-9a-f]{32}$"));

  const auto oldest = QDateTime::currentDateTimeUtc().addSecs(-kMaxAgeSeconds);
  const auto directories = QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
  for (const auto &info : directories) {
    const auto name = info.fileName().toStdString();
    const bool used =
        std::ranges::any_of(inUse, [&name](const auto &path) { return path.find(name) != std::string::npos; });
    if (!used && ourName.match(info.fileName()).hasMatch() && info.lastModified() < oldest) {
      LOG_DEBUG("removing old received file");
      QDir(info.filePath()).removeRecursively();
    }
  }
}

} // namespace deskflow::filetransfer
