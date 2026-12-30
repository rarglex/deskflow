/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/Enums.h"

#include <QString>

#include <cstdint>
#include <optional>

namespace deskflow::core {

//! How the copy of files to or from another computer is going
struct FileTransferStatus
{
  bool receiving = false;
  FileTransferState state = FileTransferState::Started;

  // only has a meaning if it failed
  FileTransferError error = FileTransferError::Unknown;

  uint32_t files = 0;
  uint64_t doneBytes = 0;
  uint64_t totalBytes = 0;

  // items that were left out, like symbolic links
  uint32_t skipped = 0;

  bool operator==(const FileTransferStatus &) const = default;

  //! Text to send it from the core to the GUI
  QString toString() const;

  //! Nothing if the text is not from toString()
  static std::optional<FileTransferStatus> fromString(const QString &text);
};

} // namespace deskflow::core
