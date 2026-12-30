/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/FileTransferStatus.h"

#include <cstdint>
#include <string>
#include <vector>

namespace deskflow {
class Computer;
}

namespace deskflow::filetransfer {

class FileWorker;

//! Most bytes to send or accept in one copy, according to the settings
uint64_t maxTransferSize();

//! Tell the GUI how a copy is going, can be called from any thread
void showStatus(const deskflow::core::FileTransferStatus &status);

//! Put received files on the clipboard, and tell the GUI
/*!
They are not there yet when this returns, if it has to be done by another process. Also deletes
older ones.
*/
void offerReceivedFiles(
    Computer &computer, FileWorker &worker, const std::vector<std::string> &paths,
    const deskflow::core::FileTransferStatus &status
);

//! Delete received files because something else was copied after them
void dropReceivedFiles(
    FileWorker &worker, const std::vector<std::string> &paths, const deskflow::core::FileTransferStatus &status
);

//! Delete old received files, but not the ones that still can be pasted
void cleanReceivedFiles(const Computer &computer, FileWorker &worker);

} // namespace deskflow::filetransfer
