/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileTransferMonitor.h"

#include <QLocale>

namespace deskflow::gui {

using deskflow::core::FileTransferError;
using deskflow::core::FileTransferState;

namespace {

// a copy that takes longer than this, or is larger, is worth a notice
constexpr qint64 kLongTimeMs = 3000;
constexpr uint64_t kLargeSize = 50 * 1024 * 1024;

QString sizeText(uint64_t bytes)
{
  return QLocale().formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeTraditionalFormat);
}

} // namespace

bool FileTransferMonitor::isLarge(const Status &status)
{
  return status.totalBytes >= kLargeSize;
}

void FileTransferMonitor::reset()
{
  m_elapsed.invalidate();
  Q_EMIT ended();
}

void FileTransferMonitor::update(const Status &status)
{
  const auto files = static_cast<int>(status.files);
  switch (status.state) {
  case FileTransferState::Started:
    m_elapsed.start();
    if (status.receiving && isLarge(status)) {
      Q_EMIT notice(
          tr("Receiving %n file(s), %1. You will be told when they can be pasted.", "", files)
              .arg(sizeText(status.totalBytes)),
          false
      );
    }
    break;

  case FileTransferState::Progress: {
    const auto total = sizeText(status.totalBytes);
    const auto text = status.receiving ? tr("Receiving files, %1").arg(total) : tr("Sending files, %1").arg(total);
    const auto percent = status.totalBytes == 0 ? 0 : status.doneBytes * 100 / status.totalBytes;
    Q_EMIT progressChanged(text, static_cast<int>(percent));
    break;
  }

  case FileTransferState::Finished:
    if (status.receiving && (isLarge(status) || (m_elapsed.isValid() && m_elapsed.elapsed() >= kLongTimeMs))) {
      Q_EMIT notice(tr("%n file(s) ready to paste.", "", files), false);
    }
    if (status.skipped > 0) {
      Q_EMIT notice(
          tr("%n copied item(s) were left out, because they are links or special files.", "",
             static_cast<int>(status.skipped)),
          true
      );
    }
    reset();
    break;

  case FileTransferState::Failed:
    // the user copied something else, and knows it
    if (status.error != FileTransferError::Replaced) {
      Q_EMIT notice(errorText(status.error), status.error != FileTransferError::Cancelled);
    }
    reset();
    break;
  }
}

QString FileTransferMonitor::errorText(FileTransferError error)
{
  switch (error) {
    using enum FileTransferError;
  case Cancelled:
  case Replaced:
    return tr("The copy of files was cancelled.");
  case TooLarge:
    return tr("The files were not copied, they are larger than the limit in the preferences.");
  case TooManyFiles:
    return tr("The files were not copied, there are too many of them. Put them in a compressed file first.");
  case NoDiskSpace:
    return tr("The files were not copied, there is not enough disk space.");
  case NameNotAllowed:
    return tr("The files were not copied, the name of one is not allowed or its path is too long.");
  case CannotRead:
    return tr("The files were not copied, one cannot be read or changed while it was being copied.");
  case CannotWrite:
    return tr("The files were not copied, they cannot be written to the disk.");
  case Damaged:
    return tr("The files were not copied, one arrived damaged. Copy them again.");
  case TurnedOff:
    return tr("The files were not copied, the other computer does not accept files.");
  case ConnectionLost:
    return tr("The files were not copied, the connection was lost.");
  case CannotPaste:
    return tr("The files arrived, but they cannot be put on the clipboard. Copy them again.");
  case Unknown:
    break;
  }
  return tr("The files were not copied.");
}

} // namespace deskflow::gui
