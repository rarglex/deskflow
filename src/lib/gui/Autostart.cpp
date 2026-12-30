/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "Autostart.h"

#include "common/Constants.h"
#include "common/PlatformInfo.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSettings>

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
#include "AutostartPortal.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDeadlineTimer>
#include <QThread>
#endif

namespace deskflow::gui::autostart {

#if defined(Q_OS_WIN)

namespace {

const auto kRunKey = QStringLiteral(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run)");

// the task manager notes here what the user turned off
const auto kApprovedKey = QStringLiteral(
    R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run)"
);

} // namespace

bool isSupported()
{
  return true;
}

bool isEnabled()
{
  if (!QSettings(kRunKey, QSettings::NativeFormat).contains(kAppName)) {
    return false;
  }
  const auto approved = QSettings(kApprovedKey, QSettings::NativeFormat).value(kAppName).toByteArray();
  return approved.isEmpty() || (approved.at(0) & 1) == 0;
}

void setEnabled(bool enabled, const std::function<void()> &onFailed)
{
  QSettings run(kRunKey, QSettings::NativeFormat);
  if (enabled) {
    const auto path = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    run.setValue(kAppName, QStringLiteral("\"%1\" --%2").arg(path, kBackgroundOption));
    QSettings(kApprovedKey, QSettings::NativeFormat).remove(kAppName);
  } else {
    run.remove(kAppName);
  }
  run.sync();
  if (run.status() != QSettings::NoError) {
    qWarning("failed to change the start at sign in");
    onFailed();
  }
}

void waitForTray()
{
  // windows tells the icon when the taskbar is ready
}

#elif defined(Q_OS_MACOS)

bool isSupported()
{
  return false;
}

bool isEnabled()
{
  return false;
}

void setEnabled(bool, const std::function<void()> &onFailed)
{
  onFailed();
}

void waitForTray()
{
  // not started by the system here
}

#else

namespace {

QString desktopFile()
{
  // in a flatpak XDG_CONFIG_HOME is private, and the file is in the one of the user
  auto config = qEnvironmentVariable("XDG_CONFIG_HOME");
  if (config.isEmpty() || deskflow::platform::isFlatpak()) {
    config = QDir::homePath() + QStringLiteral("/.config");
  }
  return QStringLiteral("%1/autostart/%2.desktop").arg(config, kRevFqdnName);
}

bool writeDesktopFile()
{
  const auto path = desktopFile();
  if (!QDir().mkpath(QFileInfo(path).path())) {
    return false;
  }
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return false;
  }
  const auto text = QStringLiteral("[Desktop Entry]\nType=Application\nName=%1\nIcon=%2\nExec=\"%3\" --%4\n")
                        .arg(kAppName, kRevFqdnName, QCoreApplication::applicationFilePath(), kBackgroundOption);
  return file.write(text.toUtf8()) != -1 && file.flush();
}

} // namespace

bool isSupported()
{
  return deskflow::platform::isFlatpak() || !deskflow::platform::isSandboxed();
}

bool isEnabled()
{
  QFile file(desktopFile());
  if (!file.open(QIODevice::ReadOnly)) {
    return false;
  }
  // desktops turn an entry off with one of these
  const auto lines = file.readAll().split('\n');
  return !lines.contains("Hidden=true") && !lines.contains("X-GNOME-Autostart-enabled=false");
}

void setEnabled(bool enabled, const std::function<void()> &onFailed)
{
  if (deskflow::platform::isFlatpak()) {
    // deleted when the portal answers
    (new AutostartPortal(onFailed))->request(enabled, {kAppId, QStringLiteral("--%1").arg(kBackgroundOption)});
    return;
  }

  if (enabled ? !writeDesktopFile() : (QFile::exists(desktopFile()) && !QFile::remove(desktopFile()))) {
    qWarning().noquote() << "failed to change the start at sign in:" << desktopFile();
    onFailed();
  }
}

void waitForTray()
{
  const auto *bus = QDBusConnection::sessionBus().interface();
  if (bus == nullptr) {
    return;
  }
  const QDeadlineTimer deadline(15000);
  while (!bus->isServiceRegistered(QStringLiteral("org.kde.StatusNotifierWatcher"))) {
    if (deadline.hasExpired()) {
      qWarning("the desktop has no tray for the icon");
      return;
    }
    QThread::msleep(200);
  }
}

#endif

} // namespace deskflow::gui::autostart
