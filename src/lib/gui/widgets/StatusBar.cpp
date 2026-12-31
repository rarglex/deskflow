/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 - 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "StatusBar.h"
#include "common/Constants.h"
#include "common/Settings.h"

#include <QEvent>
#include <QLabel>
#include <QPushButton>
#include <QTimer>

StatusBar::StatusBar(QWidget *parent)
    : QStatusBar{parent},
      m_lblSecurityIcon{new QLabel(this)},
      m_lblSecurity{new QLabel(this)},
      m_btnUpdate{new QPushButton(this)},
      m_btnLog{new QPushButton(this)},
      m_retryTimer{new QTimer(this)}
{
  const auto iconSize = QSize(fontMetrics().height(), fontMetrics().height());

  setObjectName(QStringLiteral("statusBar"));
  setSizeGripEnabled(false);
  setContentsMargins(18, 4, 18, 4);

  m_lblSecurityIcon->setVisible(false);
  m_lblSecurityIcon->setFixedSize(iconSize);
  m_lblSecurityIcon->setScaledContents(true);
  addWidget(m_lblSecurityIcon);

  m_lblSecurity->setObjectName(QStringLiteral("lblSecurity"));
  m_lblSecurity->setVisible(false);
  addWidget(m_lblSecurity);

  m_statusText = tr("%1 is not running").arg(kAppName);

  m_btnUpdate->setVisible(false);
  m_btnUpdate->setFlat(true);
  m_btnUpdate->setLayoutDirection(Qt::RightToLeft);
  m_btnUpdate->setIcon(QIcon::fromTheme(QStringLiteral("software-updates-release")));
  m_btnUpdate->setIconSize(iconSize);
  addPermanentWidget(m_btnUpdate);
  connect(m_btnUpdate, &QPushButton::clicked, this, &StatusBar::requestUpdateVersion);

  m_btnLog->setObjectName(QStringLiteral("btnLog"));
  addPermanentWidget(m_btnLog);
  connect(m_btnLog, &QPushButton::clicked, this, &StatusBar::requestToggleLog);

  m_retryTimer->setInterval(1000);
  m_retryTimer->setSingleShot(false);
  connect(m_retryTimer, &QTimer::timeout, this, &StatusBar::updateTimerLabel);

  updateText();
  adjustSize();
}

// clang-format off
void StatusBar::setStatus(ConnectionState connectionState, ProcessState processState, bool isServer)
{
  if (m_retryTimer->isActive())
    m_retryTimer->stop();
  setSecurityIconVisible(false);
  switch (processState) {
    using enum ProcessState;
    case Starting:
      m_connectionInterval = -1;
      setStatusText(tr("%1 is starting...").arg(kAppName));
      break;

    case RetryPending:
      m_connectionInterval = -1;
      setStatusText(tr("%1 will retry in a moment...").arg(kAppName));
      break;

    case Stopping:
        m_connectionInterval = -1;
      setStatusText(tr("%1 is stopping...").arg(kAppName));
      break;

    case Stopped:
      m_connectionInterval = -1;
      setStatusText(tr("%1 is not running").arg(kAppName));
      break;

    case Started: {
      switch (connectionState) {
        using enum ConnectionState;

        case Listening: {
          if (isServer) {
            setSecurityIconVisible(true);
            setStatusText(tr("%1 is waiting for clients").arg(kAppName));
          }
          break;
        }

        case Connecting:
          updateTimerLabel();
          if (Settings::value(Settings::Client::DynamicConnectionRetry).toBool())
            m_retryTimer->start();
          break;

        case Connected: {
          setSecurityIconVisible(true);
          m_connectionInterval = -1;
          if (!isServer) {
            setStatusText(tr("%1 is connected as client of %2")
                              .arg(kAppName, Settings::value(Settings::Client::RemoteHost).toString()));
          }
          break;
        }

        case Disconnected:
          setStatusText(tr("%1 is disconnected").arg(kAppName));
          m_connectionInterval = -1;
          break;
      }
    }
  }
}
// clang-format on
void StatusBar::setServerClients(const QStringList &clients)
{
  if (clients.isEmpty()) {
    setStatusText(tr("%1 is waiting for clients").arg(kAppName));
    return;
  }
  const auto clientCount = static_cast<int>(clients.size());
  static const auto comma = QStringLiteral(", ");
  //: Shown when in server mode and at least 1 client is connected
  //: %1 is replaced by the app name
  //: %2 will be a list of at least one client
  //: %n will be replaced by the number of clients (n is >=1), it is not requried to be in the translation
  const auto text = tr("%1 is connected, with %n client(s): %2", "", clientCount).arg(kAppName, clients.join(comma));
  setStatusText(text);
}

void StatusBar::setStatusText(const QString &text)
{
  m_statusText = text;
  Q_EMIT statusTextChanged(text);
}

QString StatusBar::statusText() const
{
  return m_statusText;
}

void StatusBar::setSecurityIconVisible(bool visible)
{
  m_lblSecurityIcon->setVisible(visible);
  m_lblSecurity->setVisible(visible);
}

void StatusBar::setConnectionInterval(int newInterval)
{
  m_connectionInterval = newInterval;
}

bool StatusBar::securityIconVisible() const
{
  // the window may be hidden
  return !m_lblSecurityIcon->isHidden();
}

void StatusBar::updateFound(const QString &version)
{
  m_btnUpdate->setVisible(true);
  m_btnUpdate->setToolTip(tr("A new version v%1 is available").arg(version));
}

void StatusBar::changeEvent(QEvent *e)
{
  QStatusBar::changeEvent(e);
  if (e->type() == QEvent::LanguageChange)
    updateText();
}

void StatusBar::updateText()
{
  m_btnUpdate->setText(tr("Update available"));
  setLogVisible(m_logVisible);
  setSecurityLevel(m_securityLevel);
}

void StatusBar::addInformation(QWidget *widget)
{
  removeWidget(m_btnLog);
  addPermanentWidget(widget);
  addPermanentWidget(m_btnLog);
  m_btnLog->show();
}

void StatusBar::setLogVisible(bool visible)
{
  m_logVisible = visible;
  m_btnLog->setText(visible ? tr("Hide log") : tr("Show log"));
}

void StatusBar::updateTimerLabel()
{
  QString text;
  if (m_connectionInterval < 2 || !Settings::value(Settings::Client::DynamicConnectionRetry).toBool()) {
    text = tr("%1 is connecting...").arg(kAppName);
  } else {
    text = tr("%1 is waiting %2 seconds before the next retry").arg(kAppName, QString::number(m_connectionInterval));
    m_connectionInterval--;
  }
  setStatusText(text);
}

void StatusBar::setSecurityIcon(bool encrypted)
{
  const auto icon = QIcon::fromTheme(encrypted ? QIcon::ThemeIcon::SecurityHigh : QIcon::ThemeIcon::SecurityLow);
  m_lblSecurityIcon->setPixmap(icon.pixmap(QSize(32, 32)));
  m_encrypted = encrypted;
  setSecurityLevel(m_securityLevel);
}

void StatusBar::setSecurityLevel(const QString &securityLevel)
{
  m_securityLevel = securityLevel;
  const auto txt = m_encrypted ? tr("%1 Encryption Enabled").arg(m_securityLevel) : tr("Encryption Disabled");
  m_lblSecurityIcon->setToolTip(txt);
  m_lblSecurity->setToolTip(txt);
  m_lblSecurity->setText(m_encrypted ? tr("Encrypted") : tr("Not encrypted"));
}
