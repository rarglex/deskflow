/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QHash>
#include <QMap>
#include <QObject>
#include <QStringList>

class QTimer;

namespace deskflow::gui {

//! Tells the user when another computer is lost, and how far away it is
class ConnectionMonitor : public QObject
{
  Q_OBJECT

public:
  //! A computer that comes back within \p graceMs was not lost
  explicit ConnectionMonitor(int graceMs = 5000, QObject *parent = nullptr);

  //! The names of all the computers connected now
  void setConnected(const QStringList &names);

  //! A message to \p name and its answer took \p ms
  void addLatency(const QString &name, int ms);

  const QStringList &connected() const
  {
    return m_connected;
  }

  //! In milliseconds, or -1 if not known
  int latency(const QString &name) const;

  //! Forget everything, without telling the user
  void reset();

Q_SIGNALS:
  void notice(const QString &text, bool isWarning);

  //! The names of the connected computers, with their latency if known
  void labelsChanged(const QStringList &labels);

private:
  void updateLabels();

  int m_graceMs;
  QStringList m_connected;
  QHash<QString, QList<int>> m_latencies;

  // computers that went away. there is no timer once the user knows
  QMap<QString, QTimer *> m_missing;
};

} // namespace deskflow::gui
