/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

namespace deskflow::platform {

/*!
Files copied by the user are hidden from a process that runs as SYSTEM, like the core when it is
started by the service, although it can see copied text. A short lived process with the identity
of the user can see them.
*/

//! Argument that makes the core print the copied files and exit
inline constexpr auto kPrintCopiedFilesArg = "--print-copied-files";

//! Get the paths of the files on the clipboard, in UTF-8
/*!
The clipboard must be open. Empty if something else was copied, like an image that is also offered
as a file.
*/
std::vector<std::string> copiedFilesOnOpenClipboard();

//! Write the paths of the copied files to the standard output, each one ends with a null character
/*!
Must not use the log, which writes to the standard output too.
*/
int printCopiedFiles();

//! Run a command that does the above with the identity of the token
/*!
Blocks until the process ends, but not longer than a few seconds.
*/
std::vector<std::string> readCopiedFilesFromProcess(HANDLE userToken, std::wstring command, DWORD &error);

} // namespace deskflow::platform
