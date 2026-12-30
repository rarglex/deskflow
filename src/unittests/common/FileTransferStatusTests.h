/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include <QTest>

class FileTransferStatusTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void text_roundTrip();
  void text_malformed_isRejected_data();
  void text_malformed_isRejected();
};
