/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ConnectionMonitorTests.h"

#include "gui/ConnectionMonitor.h"

#include <QSignalSpy>

using deskflow::gui::ConnectionMonitor;

void ConnectionMonitorTests::lost_isTold()
{
  ConnectionMonitor monitor(10);
  QSignalSpy notices(&monitor, &ConnectionMonitor::notice);
  monitor.setConnected({"one", "two"});
  monitor.setConnected({"two"});
  QCOMPARE(notices.count(), 0);
  QVERIFY(notices.wait(1000));
  QCOMPARE(notices.count(), 1);
  QVERIFY(notices.first().first().toString().contains("one"));
  QVERIFY(notices.first().last().toBool());
}

void ConnectionMonitorTests::shortCut_isSilent()
{
  ConnectionMonitor monitor(100);
  const QSignalSpy notices(&monitor, &ConnectionMonitor::notice);
  monitor.setConnected({"one"});
  monitor.setConnected({});
  monitor.setConnected({"one"});
  QTest::qWait(200);
  QCOMPARE(notices.count(), 0);
}

void ConnectionMonitorTests::back_isTold()
{
  ConnectionMonitor monitor(10);
  QSignalSpy notices(&monitor, &ConnectionMonitor::notice);
  monitor.setConnected({"one"});
  monitor.setConnected({});
  QVERIFY(notices.wait(1000));
  monitor.setConnected({"one"});
  QCOMPARE(notices.count(), 2);
  QVERIFY(!notices.last().last().toBool());
}

void ConnectionMonitorTests::reset_isSilent()
{
  ConnectionMonitor monitor(10);
  const QSignalSpy notices(&monitor, &ConnectionMonitor::notice);
  monitor.setConnected({"one"});
  monitor.setConnected({});
  monitor.reset();
  QTest::qWait(100);
  monitor.setConnected({"one"});
  QCOMPARE(notices.count(), 0);
}

void ConnectionMonitorTests::latency_isAveraged()
{
  ConnectionMonitor monitor;
  const QSignalSpy labels(&monitor, &ConnectionMonitor::labelsChanged);
  monitor.setConnected({"one", "two"});
  QCOMPARE(labels.last().first().toStringList(), QStringList({"one", "two"}));
  monitor.addLatency("one", 10);
  monitor.addLatency("one", 20);
  QCOMPARE(labels.last().first().toStringList(), QStringList({"one (15 ms)", "two"}));
  QCOMPARE(monitor.latency("one"), 15);
  QCOMPARE(monitor.latency("two"), -1);
  QCOMPARE(monitor.connected(), QStringList({"one", "two"}));
  for (int i = 0; i < 5; ++i) {
    monitor.addLatency("one", 40);
  }
  QCOMPARE(labels.last().first().toStringList(), QStringList({"one (40 ms)", "two"}));
}

void ConnectionMonitorTests::latency_isForgotten()
{
  ConnectionMonitor monitor;
  const QSignalSpy labels(&monitor, &ConnectionMonitor::labelsChanged);
  monitor.setConnected({"one"});
  monitor.addLatency("one", 10);
  monitor.setConnected({});
  monitor.addLatency("one", 10);
  monitor.setConnected({"one"});
  QCOMPARE(labels.last().first().toStringList(), QStringList({"one"}));
}

QTEST_MAIN(ConnectionMonitorTests)
