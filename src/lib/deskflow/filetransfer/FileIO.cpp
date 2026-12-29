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
#include <QFileInfo>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>

#include <algorithm>

namespace deskflow::filetransfer {

namespace {

const auto kPartialName = QStringLiteral(".deskflow-incoming.part");

// disk space that must be left after receiving a file
constexpr uint64_t kSpareDiskSpace = 100 * 1024 * 1024;

constexpr int kMaxAgeSeconds = 24 * 60 * 60;

constexpr auto kPrivateDirectory = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
constexpr auto kPrivateFile = QFileDevice::ReadOwner | QFileDevice::WriteOwner;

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

bool IncomingFile::open(const QString &root, const QString &name, uint64_t size)
{
  if (!QDir().mkpath(root) || !QFile::setPermissions(root, kPrivateDirectory)) {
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
  m_name = name;
  m_remaining = size;

  m_file = std::make_unique<QFile>(QStringLiteral("%1/%2").arg(m_directory, kPartialName));
  if (!QFile::setPermissions(m_directory, kPrivateDirectory) ||
      !m_file->open(QIODevice::WriteOnly | QIODevice::NewOnly, kPrivateFile)) {
    LOG_WARN("cannot create the received file");
    discard();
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
    m_file->remove();
    m_file.reset();
  }
  QDir().rmdir(m_directory);
  m_directory.clear();
}

//
// Received files directory
//

QString receivedFilesRoot()
{
  // inside a Flatpak this is below ~/.var/app, where the file manager of the host can see it too
  return QStringLiteral("%1/deskflow/received")
      .arg(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation));
}

void removeOldReceivedFiles(const QString &root)
{
  static const QRegularExpression ourName(QStringLiteral("^[0-9a-f]{32}$"));

  const auto oldest = QDateTime::currentDateTimeUtc().addSecs(-kMaxAgeSeconds);
  const auto directories = QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
  for (const auto &info : directories) {
    if (ourName.match(info.fileName()).hasMatch() && info.lastModified() < oldest) {
      LOG_DEBUG("removing old received file");
      QDir(info.filePath()).removeRecursively();
    }
  }
}

} // namespace deskflow::filetransfer
