/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileTransferStatusTests.h"

#include "common/FileTransferStatus.h"

using namespace deskflow::core;

void FileTransferStatusTests::text_roundTrip()
{
  const FileTransferStatus status{
      true, FileTransferState::Failed, FileTransferError::NoDiskSpace, 3, 5, 6ULL * 1024 * 1024 * 1024, 2
  };
  const auto text = status.toString();
  QCOMPARE(text, QStringLiteral("receiving,Failed,NoDiskSpace,3,5,6442450944,2"));
  QVERIFY(FileTransferStatus::fromString(text) == status);
}

void FileTransferStatusTests::text_malformed_isRejected_data()
{
  QTest::addColumn<QString>("text");
  QTest::newRow("empty") << "";
  QTest::newRow("short") << "sending,Started,Unknown,1,2,3";
  QTest::newRow("state") << "sending,Nothing,Unknown,1,2,3,4";
  QTest::newRow("error") << "sending,Started,Nothing,1,2,3,4";
  QTest::newRow("number") << "sending,Started,Unknown,1,-2,3,4";
}

void FileTransferStatusTests::text_malformed_isRejected()
{
  QFETCH(QString, text);
  QVERIFY(!FileTransferStatus::fromString(text).has_value());
}

QTEST_MAIN(FileTransferStatusTests)
