/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <optional>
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

//! Argument that makes the core put files on the clipboard and exit
/*!
Followed by a directory, whose files are the ones to copy, and the sequence number that the
clipboard must have.
*/
inline constexpr auto kOfferFilesArg = "--offer-files";

//! Marks what we put on the clipboard, so it is not taken for something that the user copied
inline constexpr auto kOwnershipFormatName = L"Deskflow Ownership";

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

//! Put files on the clipboard, given their absolute paths
/*!
The clipboard must be open and empty.
*/
bool addFilesToOpenClipboard(const std::vector<std::wstring> &paths);

//! Put the files of a directory on the clipboard, and write its new sequence number to the standard output
/*!
Does nothing if the sequence number is not \p expected, because then the user has copied something.
Must not use the log either.
*/
int offerFiles(const std::wstring &directory, DWORD expected);

//! Handle the arguments above
/*!
Returns nothing if there are none and the core must start as usual. Must be called before anything
writes to the standard output.
*/
std::optional<int> runClipboardCommand();

//! Convert from UTF-8, empty on error
std::wstring toWide(const std::string &text);

//! Run this program with an argument, with the identity of the token
/*!
Returns what it writes to its standard output. Blocks until it ends, but not longer than a few
seconds.
*/
std::string runCoreAsUser(HANDLE userToken, const std::wstring &arguments, DWORD &error);

//! Run a command with the identity of the token, as above
std::string runProcessAsUser(HANDLE userToken, std::wstring command, DWORD &error);

//! Get the files that printCopiedFiles() prints with the identity of the token
std::vector<std::string> readCopiedFilesFromProcess(HANDLE userToken, DWORD &error);

} // namespace deskflow::platform
