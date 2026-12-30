/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QString>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace deskflow::filetransfer {

//! Most files accepted in one copy
inline constexpr uint32_t kMaxManifestEntries = 10000;

//! One file offered to the other computer
/*!
Only the name travels, never the path it has on the computer it came from.
*/
struct FileEntry
{
  std::string name;
  uint64_t size = 0;

  bool operator==(const FileEntry &) const = default;
};

//! Serialize the list of offered files
std::string encodeManifest(const std::vector<FileEntry> &entries);

//! Parse a list of offered files
/*!
The data comes from the network. Returns nothing unless it is exactly well formed.
The names still have to go through safeFileName().
*/
std::optional<std::vector<FileEntry>> decodeManifest(const std::string &data);

//! Check a file name received from the other computer
/*!
Returns the name to use, or nothing if it is anything other than a plain name for a file in the
current directory, such as a path, a parent directory or a drive.
*/
std::optional<QString> safeFileName(const std::string &name);

//! Change a file name that Windows does not allow into one it does
/*!
\p name must come from safeFileName(). Longer names than \p maxLength lose the end, but not the
extension.
*/
QString windowsFileName(const QString &name, qsizetype maxLength);

} // namespace deskflow::filetransfer
