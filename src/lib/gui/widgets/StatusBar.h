/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 - 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QStatusBar>

#include "common/Enums.h"

class QPushButton;
class QLabel;

using ProcessState = deskflow::core::ProcessState;
using ConnectionState = deskflow::core::ConnectionState;

//! Knows the status as text, and shows how safe the connection is
class StatusBar : public QStatusBar
{
  Q_OBJECT
public:
  explicit StatusBar(QWidget *parent = nullptr);
  void setStatus(ConnectionState connectionState, ProcessState processState, bool isServer);
  void setServerClients(const QStringList &clients);
  QString statusText() const;
  void setSecurityIconVisible(bool visible);
  void setConnectionInterval(int newInterval);
  bool securityIconVisible() const;
  void updateSecurityInfo(bool encrypted);
  void setSecurityIcon(bool encrypted);
  void setSecurityLevel(const QString &securityLevel);
  void updateFound(const QString &version);
  void setLogVisible(bool visible);
  //! Adds a widget before the button of the log, which stays the last one
  void addInformation(QWidget *widget);

Q_SIGNALS:
  void statusTextChanged(const QString &text);
  void requestUpdateVersion();
  void requestToggleLog();

protected:
  void changeEvent(QEvent *e) override;

private:
  void updateText();
  void updateTimerLabel();
  void setStatusText(const QString &text);
  QLabel *m_lblSecurityIcon = nullptr;
  QLabel *m_lblSecurity = nullptr;
  QPushButton *m_btnUpdate = nullptr;
  QPushButton *m_btnLog = nullptr;
  QString m_statusText;
  bool m_encrypted = false;
  bool m_logVisible = false;
  QString m_securityLevel;
  int m_connectionInterval = -1;
  QTimer *m_retryTimer = nullptr;
};
