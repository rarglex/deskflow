/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include <QTest>

class ComputersViewTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void few_areAllShown();
  void many_areJoined();
  void connected_areShownFirst();
  void names_areAccessible();
};
