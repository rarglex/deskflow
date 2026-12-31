/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QList>
#include <QWidget>

//! Draws this computer and the ones it shares its keyboard and mouse with
class ComputersView : public QWidget
{
  Q_OBJECT

public:
  struct Peer
  {
    QString name;
    QString detail;
    bool connected = false;
    //! Drawn before this computer instead of after it
    bool before = false;

    bool operator==(const Peer &) const = default;
  };

  // more than this do not fit, the last one says how many are left
  static constexpr int kMaxPeers = 3;

  explicit ComputersView(QWidget *parent = nullptr);

  void setComputers(const QString &localName, const QString &localDetail, const QList<Peer> &peers);
  void setAccent(const QColor &accent);

  //! The peers that are drawn, after the ones that do not fit were joined
  const QList<Peer> &shownPeers() const
  {
    return m_peers;
  }

  QSize sizeHint() const override;

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  void updateDescription();

  QString m_localName;
  QString m_localDetail;
  QList<Peer> m_peers;
  QColor m_accent;
};
