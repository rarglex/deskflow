/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include <QTest>

class FileTransferMonitorTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void smallCopy_isSilent();
  void largeCopy_isAnnounced();
  void failure_isExplained();
  void replaced_isSilent();
  void skippedItems_areReported();
  void progress_hasPercent();
};
