/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ComputersViewTests.h"

#include "gui/widgets/ComputersView.h"

using Peer = ComputersView::Peer;

void ComputersViewTests::few_areAllShown()
{
  const QList<Peer> peers{{"one", "", true, false}, {"two", "", false, true}, {"three", "", false, false}};
  ComputersView view;
  view.setComputers("here", "This computer", peers);
  QCOMPARE(view.shownPeers(), peers);
}

void ComputersViewTests::many_areJoined()
{
  ComputersView view;
  view.setComputers("here", "", {{"one"}, {"two"}, {"three"}, {"four"}, {"five"}});
  QCOMPARE(view.shownPeers().size(), ComputersView::kMaxPeers);
  QCOMPARE(view.shownPeers().at(1).name, "two");
  QVERIFY(view.shownPeers().last().name.contains("3"));
  QVERIFY(!view.shownPeers().last().connected);
}

void ComputersViewTests::connected_areShownFirst()
{
  ComputersView view;
  view.setComputers("here", "", {{"one"}, {"two"}, {"three"}, {"four", "", true}});
  QCOMPARE(view.shownPeers().first().name, "four");
}

void ComputersViewTests::names_areAccessible()
{
  ComputersView view;
  view.setComputers("here", "This computer", {{"one", "5 ms", true}});
  QCOMPARE(view.accessibleName(), "here, This computer; one, 5 ms");
}

QTEST_MAIN(ComputersViewTests)
