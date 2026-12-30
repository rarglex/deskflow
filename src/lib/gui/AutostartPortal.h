/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantMap>

#include <functional>

//! Asks the desktop to start a sandboxed application at sign in
/*!
See org.freedesktop.portal.Background. The object deletes itself.
*/
class AutostartPortal : public QObject
{
  Q_OBJECT

public:
  explicit AutostartPortal(const std::function<void()> &onFailed);
  void request(bool enabled, const QStringList &command);

private Q_SLOTS:
  void handleResponse(uint response, const QVariantMap &results);

private:
  void finish(bool ok);

  std::function<void()> m_onFailed;
  bool m_enabled = false;
};
