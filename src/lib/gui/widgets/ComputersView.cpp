/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ComputersView.h"

#include "gui/StyleUtils.h"

#include <QPainter>

#include <algorithm>

namespace {

constexpr int kScreenHeight = 82;
constexpr int kMaxScreenWidth = 132;
constexpr int kStandHeight = 14;
constexpr int kGap = 36;
constexpr int kTextGap = 8;
constexpr double kRadius = 8;

} // namespace

ComputersView::ComputersView(QWidget *parent) : QWidget(parent), m_accent{palette().color(QPalette::Highlight)}
{
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void ComputersView::setComputers(const QString &localName, const QString &localDetail, const QList<Peer> &peers)
{
  auto shown = peers;
  if (shown.size() > kMaxPeers) {
    // the connected ones are the ones that matter
    std::ranges::stable_sort(shown, [](const Peer &a, const Peer &b) { return a.connected && !b.connected; });
    const auto hidden = static_cast<int>(shown.size()) - (kMaxPeers - 1);
    const auto rest = shown.mid(kMaxPeers - 1);
    const bool connected = std::ranges::any_of(rest, [](const Peer &peer) { return peer.connected; });
    shown = shown.first(kMaxPeers - 1);
    //: %n is how many computers there are besides the ones that are shown
    shown.append({tr("%n more", "", hidden), QString(), connected, false});
  }

  if (localName == m_localName && localDetail == m_localDetail && shown == m_peers) {
    return;
  }
  m_localName = localName;
  m_localDetail = localDetail;
  m_peers = shown;
  updateDescription();
  update();
}

void ComputersView::setAccent(const QColor &accent)
{
  m_accent = accent;
  update();
}

QSize ComputersView::sizeHint() const
{
  return {kMaxScreenWidth * 2 + kGap * 2, kScreenHeight + kStandHeight + kTextGap + fontMetrics().height() * 2 + 6};
}

void ComputersView::updateDescription()
{
  QStringList lines{QStringLiteral("%1, %2").arg(m_localName, m_localDetail)};
  for (const auto &peer : std::as_const(m_peers)) {
    lines.append(peer.detail.isEmpty() ? peer.name : QStringLiteral("%1, %2").arg(peer.name, peer.detail));
  }
  setAccessibleName(lines.join(QStringLiteral("; ")));
  // the names may be cut
  setToolTip(lines.join('\n'));
}

void ComputersView::paintEvent(QPaintEvent *)
{
  struct Item
  {
    Peer peer;
    bool local;
  };
  QList<Item> items;
  for (const auto &peer : std::as_const(m_peers)) {
    if (peer.before) {
      items.append({peer, false});
    }
  }
  const auto localIndex = items.size();
  const bool anyConnected = std::ranges::any_of(m_peers, [](const Peer &peer) { return peer.connected; });
  items.append({{m_localName, m_localDetail, anyConnected, false}, true});
  for (const auto &peer : std::as_const(m_peers)) {
    if (!peer.before) {
      items.append({peer, false});
    }
  }

  const auto count = static_cast<int>(items.size());
  const auto screenWidth = std::min(kMaxScreenWidth, (width() - kGap * (count - 1)) / count);
  const auto totalWidth = screenWidth * count + kGap * (count - 1);

  const auto text = palette().color(QPalette::WindowText);
  const auto back = palette().color(QPalette::Base);
  const auto muted = deskflow::gui::mixColors(text, back, 0.35);
  const auto off = deskflow::gui::mixColors(text, back, 0.75);

  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);

  auto nameFont = font();
  nameFont.setWeight(QFont::DemiBold);

  double x = (width() - totalWidth) / 2.0;
  for (int i = 0; i < count; ++i, x += screenWidth + kGap) {
    const auto &[peer, local] = items.at(i);
    const auto color = peer.connected ? m_accent : off;

    // each line belongs to the computer that is further from this one
    if (i + 1 < count) {
      const bool connected = items.at(i < localIndex ? i : i + 1).peer.connected;
      painter.setPen(QPen(connected ? m_accent : off, 2, connected ? Qt::SolidLine : Qt::DashLine, Qt::FlatCap));
      const QPointF start(x + screenWidth, kScreenHeight / 2.0);
      painter.drawLine(start, start + QPointF(kGap, 0));
    }

    QColor fill = Qt::transparent;
    if (peer.connected) {
      fill = local ? m_accent : deskflow::gui::mixColors(m_accent, back, 0.85);
    }
    painter.setPen(QPen(color, 2));
    painter.setBrush(fill);
    painter.drawRoundedRect(QRectF(x + 1, 1, screenWidth - 2, kScreenHeight - 2), kRadius, kRadius);

    const auto middle = x + screenWidth / 2.0;
    painter.setPen(QPen(color, 2, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(QPointF(middle, kScreenHeight), QPointF(middle, kScreenHeight + kStandHeight - 2));
    painter.drawLine(
        QPointF(middle - 16, kScreenHeight + kStandHeight - 1), QPointF(middle + 16, kScreenHeight + kStandHeight - 1)
    );

    // a name may use the space between the computers, but not all of it
    const auto textWidth = std::min(screenWidth + kGap - 8.0, 2 * std::min(middle, width() - middle));
    QRectF line(middle - textWidth / 2.0, kScreenHeight + kStandHeight + kTextGap, textWidth, 0);
    const auto drawLine = [&painter, &line](const QFont &font, const QColor &pen, const QString &value) {
      const QFontMetrics metrics(font, painter.device());
      line.setHeight(metrics.height());
      painter.setFont(font);
      painter.setPen(pen);
      painter.drawText(
          line, Qt::AlignCenter, metrics.elidedText(value, Qt::ElideRight, static_cast<int>(line.width()))
      );
      line.translate(0, metrics.height() + 2);
    };
    drawLine(nameFont, text, peer.name);
    drawLine(font(), muted, peer.detail);
  }
}
