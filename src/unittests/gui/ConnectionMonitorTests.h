/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include <QTest>

class ConnectionMonitorTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void lost_isTold();
  void shortCut_isSilent();
  void back_isTold();
  void reset_isSilent();
  void latency_isAveraged();
  void latency_isForgotten();
};
