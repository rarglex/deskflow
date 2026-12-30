/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "AutostartPortal.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDebug>
#include <QUuid>

AutostartPortal::AutostartPortal(const std::function<void()> &onFailed) : m_onFailed(onFailed)
{
  // do nothing
}

void AutostartPortal::request(bool enabled, const QStringList &command)
{
  m_enabled = enabled;

  // listen before asking, the path of the answer follows from the token
  auto bus = QDBusConnection::sessionBus();
  const auto token = QStringLiteral("deskflow_%1").arg(QUuid::createUuid().toString(QUuid::Id128));
  auto sender = bus.baseService().mid(1);
  sender.replace('.', '_');
  bus.connect(
      QStringLiteral("org.freedesktop.portal.Desktop"),
      QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token),
      QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"), this,
      SLOT(handleResponse(uint, QVariantMap))
  );

  auto message = QDBusMessage::createMethodCall(
      QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
      QStringLiteral("org.freedesktop.portal.Background"), QStringLiteral("RequestBackground")
  );
  const QVariantMap options = {
      {QStringLiteral("handle_token"), token},
      {QStringLiteral("reason"), tr("Share the mouse and keyboard as soon as you sign in.")},
      {QStringLiteral("autostart"), enabled},
      {QStringLiteral("commandline"), command},
  };
  message << QString() << options;

  auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
    if (watcher->isError()) {
      qWarning().noquote() << "background portal:" << watcher->error().message();
      finish(false);
    }
  });
}

void AutostartPortal::handleResponse(uint response, const QVariantMap &results)
{
  finish(response == 0 && results.value(QStringLiteral("autostart")).toBool() == m_enabled);
}

void AutostartPortal::finish(bool ok)
{
  if (!ok) {
    qWarning("the desktop did not change the start at sign in");
    m_onFailed();
  }
  deleteLater();
}
