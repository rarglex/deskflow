/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/PasteFiles.h"

#include "base/Log.h"
#include "common/Settings.h"
#include "deskflow/Computer.h"
#include "deskflow/filetransfer/FileIO.h"
#include "deskflow/filetransfer/FileWorker.h"
#include "deskflow/ipc/CoreIpc.h"

namespace deskflow::filetransfer {

using deskflow::core::FileTransferError;
using deskflow::core::FileTransferState;
using deskflow::core::FileTransferStatus;

namespace {

void showResult(bool ok, FileTransferStatus status)
{
  if (ok) {
    LOG_INFO("the received files are ready to paste");
  } else {
    LOG_WARN("cannot put the received files on the clipboard");
  }
  status.state = ok ? FileTransferState::Finished : FileTransferState::Failed;
  status.error = FileTransferError::CannotPaste;
  showStatus(status);
}

} // namespace

uint64_t maxTransferSize()
{
  constexpr uint64_t gigabyte = 1024 * 1024 * 1024;
  return Settings::value(Settings::Core::FileClipboardLimit).toUInt() * gigabyte;
}

void showStatus(const FileTransferStatus &status)
{
  ipcSendIfConnected(QStringLiteral("fileTransfer"), status.toString());
}

void offerReceivedFiles(
    Computer &computer, FileWorker &worker, const std::vector<std::string> &paths, const FileTransferStatus &status
)
{
  if (auto writer = computer.getClipboardFilesWriter(paths)) {
    worker.run([writer = std::move(writer), status] { showResult(writer(), status); });
  } else {
    showResult(computer.setClipboardFiles(paths), status);
  }
  cleanReceivedFiles(computer, worker);
}

void dropReceivedFiles(FileWorker &worker, const std::vector<std::string> &paths, const FileTransferStatus &status)
{
  LOG_INFO("not using the received files, something else was copied after them");
  worker.run([paths] { removeReceivedFiles(paths); });

  auto failed = status;
  failed.state = FileTransferState::Failed;
  failed.error = FileTransferError::Replaced;
  showStatus(failed);
}

void cleanReceivedFiles(const Computer &computer, FileWorker &worker)
{
  worker.run([reader = computer.getOfferedFilesReader()] {
    std::vector<std::string> inUse;
    if (reader) {
      auto files = reader();
      if (!files.has_value()) {
        return;
      }
      inUse = std::move(*files);
    }
    removeOldReceivedFiles(receivedFilesRoot(), inUse);
  });
}

} // namespace deskflow::filetransfer
