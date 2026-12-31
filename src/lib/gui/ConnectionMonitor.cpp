/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ConnectionMonitor.h"

#include <QTimer>

#include <numeric>

namespace deskflow::gui {

namespace {

// a single measurement jumps too much on a wireless network
constexpr auto kLatencySamples = 5;

} // namespace

ConnectionMonitor::ConnectionMonitor(int graceMs, QObject *parent) : QObject(parent), m_graceMs(graceMs)
{
  // do nothing
}

void ConnectionMonitor::setConnected(const QStringList &names)
{
  for (const auto &name : std::as_const(m_connected)) {
    if (names.contains(name)) {
      continue;
    }
    m_latencies.remove(name);
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, name, timer] {
      m_missing[name] = nullptr;
      timer->deleteLater();
      Q_EMIT notice(tr("The connection with %1 was lost.").arg(name), true);
    });
    m_missing.insert(name, timer);
    timer->start(m_graceMs);
  }

  for (const auto &name : names) {
    if (!m_missing.contains(name)) {
      continue;
    }
    if (auto *timer = m_missing.take(name); timer != nullptr) {
      delete timer;
    } else {
      Q_EMIT notice(tr("Connected with %1 again.").arg(name), false);
    }
  }

  m_connected = names;
  updateLabels();
}

void ConnectionMonitor::addLatency(const QString &name, int ms)
{
  if (!m_connected.contains(name)) {
    return;
  }
  auto &samples = m_latencies[name];
  samples.append(ms);
  if (samples.size() > kLatencySamples) {
    samples.removeFirst();
  }
  updateLabels();
}

void ConnectionMonitor::reset()
{
  qDeleteAll(m_missing);
  m_missing.clear();
  m_latencies.clear();
  m_connected.clear();
}

int ConnectionMonitor::latency(const QString &name) const
{
  const auto samples = m_latencies.value(name);
  if (samples.isEmpty()) {
    return -1;
  }
  return std::accumulate(samples.begin(), samples.end(), 0) / static_cast<int>(samples.size());
}

void ConnectionMonitor::updateLabels()
{
  QStringList labels;
  for (const auto &name : std::as_const(m_connected)) {
    if (const auto average = latency(name); average < 0) {
      labels.append(name);
    } else {
      //: %1 is the name of a computer, %2 is how long a message takes to go there and back in milliseconds
      labels.append(tr("%1 (%2 ms)").arg(name, QString::number(average)));
    }
  }
  Q_EMIT labelsChanged(labels);
}

} // namespace deskflow::gui
