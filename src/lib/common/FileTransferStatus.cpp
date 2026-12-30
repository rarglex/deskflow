/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "common/FileTransferStatus.h"

#include <QMetaEnum>
#include <QStringList>

namespace deskflow::core {

QString FileTransferStatus::toString() const
{
  return QStringList{
      receiving ? QStringLiteral("receiving") : QStringLiteral("sending"),
      QString::fromLatin1(QMetaEnum::fromType<FileTransferState>().valueToKey(static_cast<int>(state))),
      QString::fromLatin1(QMetaEnum::fromType<FileTransferError>().valueToKey(static_cast<int>(error))),
      QString::number(files),
      QString::number(doneBytes),
      QString::number(totalBytes),
      QString::number(skipped)
  }
      .join(u',');
}

std::optional<FileTransferStatus> FileTransferStatus::fromString(const QString &text)
{
  const auto parts = text.split(u',');
  if (parts.size() != 7) {
    return std::nullopt;
  }

  FileTransferStatus status;
  status.receiving = parts[0] == QStringLiteral("receiving");
  bool ok[6] = {};
  const auto state = QMetaEnum::fromType<FileTransferState>().keyToValue(parts[1].toLatin1().constData(), &ok[0]);
  const auto error = QMetaEnum::fromType<FileTransferError>().keyToValue(parts[2].toLatin1().constData(), &ok[1]);
  status.files = parts[3].toUInt(&ok[2]);
  status.doneBytes = parts[4].toULongLong(&ok[3]);
  status.totalBytes = parts[5].toULongLong(&ok[4]);
  status.skipped = parts[6].toUInt(&ok[5]);
  for (const auto partOk : ok) {
    if (!partOk) {
      return std::nullopt;
    }
  }
  status.state = static_cast<FileTransferState>(state);
  status.error = static_cast<FileTransferError>(error);
  return status;
}

} // namespace deskflow::core
