/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "AutostartTests.h"

#include "common/PlatformInfo.h"
#include "gui/Autostart.h"

#include <QFile>
#include <QSettings>

using namespace deskflow::gui;

namespace {

void failed()
{
  QFAIL("the state was not changed");
}

// a flatpak asks the desktop, which there is none of where packages are built
bool canBeTested()
{
  return autostart::isSupported() && !deskflow::platform::isFlatpak();
}

} // namespace

void AutostartTests::initTestCase()
{
  if (!canBeTested()) {
    QSKIP("not supported here");
  }
  qputenv("XDG_CONFIG_HOME", m_config.path().toUtf8());
  m_wasEnabled = autostart::isEnabled();
}

void AutostartTests::cleanupTestCase()
{
  // on windows this is the registry of whoever runs the tests
  if (canBeTested()) {
    autostart::setEnabled(m_wasEnabled, failed);
  }
}

void AutostartTests::canBeTurnedOnAndOff()
{
  autostart::setEnabled(true, failed);
  QVERIFY(autostart::isEnabled());
  autostart::setEnabled(false, failed);
  QVERIFY(!autostart::isEnabled());
  autostart::setEnabled(false, failed);
  QVERIFY(!autostart::isEnabled());
}

void AutostartTests::turnedOffBySystem_isOff()
{
  autostart::setEnabled(true, failed);

#if defined(Q_OS_WIN)
  QSettings(
      R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run)",
      QSettings::NativeFormat
  )
      .setValue("Deskflow", QByteArray::fromHex("030000000000000000000000"));
#else
  QFile file(m_config.filePath("autostart/org.deskflow.deskflow.desktop"));
  QVERIFY(file.open(QIODevice::Append));
  file.write("X-GNOME-Autostart-enabled=false\n");
  file.close();
#endif

  QVERIFY(!autostart::isEnabled());
  autostart::setEnabled(true, failed);
  QVERIFY(autostart::isEnabled());
}

QTEST_MAIN(AutostartTests)
