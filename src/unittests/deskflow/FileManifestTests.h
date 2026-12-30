/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include <QTest>

class FileManifestTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void manifest_roundTrip();
  void manifest_malformed_isRejected_data();
  void manifest_malformed_isRejected();
  void safeFileName_accepted_data();
  void safeFileName_accepted();
  void safeFileName_rejected_data();
  void safeFileName_rejected();
  void windowsFileName_data();
  void windowsFileName();
  void numberedFileName();
};
