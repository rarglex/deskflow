/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/PasteFiles.h"

#include "base/Log.h"
#include "deskflow/Computer.h"
#include "deskflow/filetransfer/FileIO.h"
#include "deskflow/filetransfer/FileWorker.h"

namespace deskflow::filetransfer {

namespace {

void logResult(bool ok)
{
  if (ok) {
    LOG_INFO("the received file is ready to paste");
  } else {
    LOG_WARN("cannot put the received file on the clipboard");
  }
}

} // namespace

void offerReceivedFile(Computer &computer, FileWorker &worker, const std::string &path)
{
  if (auto writer = computer.getClipboardFilesWriter({path})) {
    worker.run([writer = std::move(writer)] { logResult(writer()); });
  } else {
    logResult(computer.setClipboardFiles({path}));
  }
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
