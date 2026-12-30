/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <string>

namespace deskflow {
class Computer;
}

namespace deskflow::filetransfer {

class FileWorker;

//! Put a received file on the clipboard
/*!
It is not there yet when this returns, if it has to be done by another process.
*/
void offerReceivedFile(Computer &computer, FileWorker &worker, const std::string &path);

//! Delete old received files, but not the ones that still can be pasted
void cleanReceivedFiles(const Computer &computer, FileWorker &worker);

} // namespace deskflow::filetransfer
