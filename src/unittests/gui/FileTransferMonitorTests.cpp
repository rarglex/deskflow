/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileTransferMonitorTests.h"

#include "gui/FileTransferMonitor.h"

#include <QSignalSpy>

using namespace deskflow::core;
using deskflow::gui::FileTransferMonitor;

namespace {

constexpr uint64_t kGigabyte = 1024 * 1024 * 1024;

FileTransferStatus status(FileTransferState state, uint64_t total, uint64_t done = 0)
{
  return {true, state, FileTransferError::Unknown, 2, done, total, 0};
}

} // namespace

void FileTransferMonitorTests::smallCopy_isSilent()
{
  FileTransferMonitor monitor;
  const QSignalSpy notices(&monitor, &FileTransferMonitor::notice);
  monitor.update(status(FileTransferState::Started, 1000));
  monitor.update(status(FileTransferState::Finished, 1000, 1000));
  QCOMPARE(notices.count(), 0);
}

void FileTransferMonitorTests::largeCopy_isAnnounced()
{
  FileTransferMonitor monitor;
  const QSignalSpy notices(&monitor, &FileTransferMonitor::notice);
  const QSignalSpy ended(&monitor, &FileTransferMonitor::ended);
  monitor.update(status(FileTransferState::Started, 6 * kGigabyte));
  QCOMPARE(notices.count(), 1);
  QVERIFY(notices.at(0).at(0).toString().contains("GB"));
  monitor.update(status(FileTransferState::Finished, 6 * kGigabyte, 6 * kGigabyte));
  QCOMPARE(notices.count(), 2);
  QCOMPARE(notices.at(1).at(1).toBool(), false);
  QCOMPARE(ended.count(), 1);
}

void FileTransferMonitorTests::failure_isExplained()
{
  FileTransferMonitor monitor;
  const QSignalSpy notices(&monitor, &FileTransferMonitor::notice);
  auto failed = status(FileTransferState::Failed, 1000);
  failed.error = FileTransferError::NoDiskSpace;
  monitor.update(failed);
  QCOMPARE(notices.count(), 1);
  QVERIFY(notices.at(0).at(0).toString().contains("disk space"));
  QCOMPARE(notices.at(0).at(1).toBool(), true);
}

void FileTransferMonitorTests::replaced_isSilent()
{
  FileTransferMonitor monitor;
  const QSignalSpy notices(&monitor, &FileTransferMonitor::notice);
  const QSignalSpy ended(&monitor, &FileTransferMonitor::ended);
  auto failed = status(FileTransferState::Failed, 1000);
  failed.error = FileTransferError::Replaced;
  monitor.update(failed);
  QCOMPARE(notices.count(), 0);
  QCOMPARE(ended.count(), 1);
}

void FileTransferMonitorTests::skippedItems_areReported()
{
  FileTransferMonitor monitor;
  const QSignalSpy notices(&monitor, &FileTransferMonitor::notice);
  auto finished = status(FileTransferState::Finished, 1000, 1000);
  finished.receiving = false;
  finished.skipped = 3;
  monitor.update(finished);
  QCOMPARE(notices.count(), 1);
  QVERIFY(notices.at(0).at(0).toString().contains('3'));
}

void FileTransferMonitorTests::progress_hasPercent()
{
  FileTransferMonitor monitor;
  const QSignalSpy progress(&monitor, &FileTransferMonitor::progressChanged);
  monitor.update(status(FileTransferState::Progress, 6 * kGigabyte, 3 * kGigabyte));
  monitor.update(status(FileTransferState::Progress, 0));
  QCOMPARE(progress.at(0).at(1).toInt(), 50);
  QCOMPARE(progress.at(1).at(1).toInt(), 0);
}

QTEST_MAIN(FileTransferMonitorTests)
