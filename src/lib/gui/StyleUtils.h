/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2024 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QDir>
#include <QFileInfoList>
#include <QFontDatabase>
#include <QIcon>
#include <QPalette>
#include <QStyleHints>

#include "common/Constants.h"

namespace deskflow::gui {

/**
 * @brief Detects dark mode in a universal manner (all Qt versions).
 * Until better platform support is added, it's more reliable to use the old way (compare text and window lightness),
 * because the newer versions in Qt 6.5+ are not always correct and some return `UnknownScheme`.
 * https://www.qt.io/blog/dark-mode-on-windows-11-with-qt-6.5
 */
inline bool isDarkMode()
{
  const QPalette defaultPalette;
  const auto text = defaultPalette.color(QPalette::WindowText);
  const auto window = defaultPalette.color(QPalette::Window);
  return text.lightness() > window.lightness();
}
/**
 * @brief get a string for the iconMode
 * @returns "dark" or "light"
 */
inline QString iconMode()
{
  return isDarkMode() ? QStringLiteral("dark") : QStringLiteral("light");
}

inline void updateIconTheme()
{
  // Sets the fallback icon path and fallback theme
  const auto themeName = QStringLiteral("%1-%2").arg(kAppId, iconMode());
  if (QIcon::themeName().isEmpty() || QIcon::themeName().startsWith(kAppId))
    QIcon::setThemeName(themeName);
  else
    QIcon::setFallbackThemeName(themeName);
  QIcon::setFallbackSearchPaths({QStringLiteral(":/icons/%1").arg(themeName)});
}

/**
 * @brief Mix two colors, 0 gives \p from and 1 gives \p to
 */
inline QColor mixColors(const QColor &from, const QColor &to, double amount)
{
  const auto mix = [amount](int a, int b) { return static_cast<int>(a + (b - a) * amount); };
  return {mix(from.red(), to.red()), mix(from.green(), to.green()), mix(from.blue(), to.blue())};
}

/**
 * @brief The color of the main window's active things, the blue of the logo
 */
inline QColor accentColor()
{
  return isDarkMode() ? QColor(0x7d, 0xa2, 0xf0) : QColor(0x33, 0x66, 0xcc);
}

/**
 * @brief The look of the main window. Follows the colors of the system, also when they have a high contrast.
 * The selectors are ids, because the dialogs are children of the main window and keep the usual look.
 */
inline QString mainWindowStyle()
{
  const QPalette palette;
  const auto text = palette.color(QPalette::WindowText);
  const auto back = palette.color(QPalette::Base);
  const auto accent = accentColor();

  return QString::fromLatin1(R"(
    #topLevelWidget, #statusBar { background: %1; color: %2; }
    #statusBar { border-top: 1px solid %4; }
    #statusBar::item { border: none; }
    #lblHeadline { color: %2; font-size: 26px; font-weight: 600; }
    #lblDetail { color: %3; font-size: 14px; }
    #lblFileTransfer { color: %2; }
    #lblFileTransferPercent, #lblSecurity, #lblIpAddresses { color: %3; }
    #rbModeServer, #rbModeClient { color: %2; spacing: 10px; }
    #rbModeServer::indicator, #rbModeClient::indicator {
      width: 14px; height: 14px; border: 1px solid %3; border-radius: 8px; background: %1;
    }
    #rbModeServer::indicator:hover, #rbModeClient::indicator:hover,
    #rbModeServer::indicator:focus, #rbModeClient::indicator:focus { border: 2px solid %5; width: 12px; height: 12px; }
    #fileTransferProgress { border: none; border-radius: 3px; background: %4; }
    #fileTransferProgress::chunk { border-radius: 3px; background: %5; }
    #btnMenu { border: 1px solid transparent; border-radius: 8px; background: transparent; }
    #btnMenu::menu-indicator { image: none; }
    #btnMenu:hover, #btnMenu:open { background: %4; }
    #btnMenu:focus { border-color: %5; }
    #btnLog {
      color: %2; background: transparent; border: 1px solid %4; border-radius: 6px; padding: 3px 10px;
    }
    #btnLog:hover { background: %4; }
    #btnLog:focus { border-color: %5; }
    #btnConfigureServer, #btnChangeAddress, #btnCancelFileTransfer, #btnToggleCore {
      background: %6; color: %2; border: 1px solid %4; border-radius: 8px;
      padding: 0 12px; font-size: 14px; font-weight: 600;
    }
    #btnConfigureServer:hover, #btnChangeAddress:hover, #btnCancelFileTransfer:hover, #btnToggleCore:hover {
      background: %4;
    }
    #btnConfigureServer:focus, #btnChangeAddress:focus, #btnCancelFileTransfer:focus, #btnToggleCore:focus {
      border-color: %5;
    }
    #btnChangeAddress[primary="true"], #btnToggleCore[primary="true"] {
      background: %5; color: %7; border-color: %5;
    }
    #btnChangeAddress[primary="true"]:hover, #btnToggleCore[primary="true"]:hover { background: %8; }
    #btnChangeAddress[primary="true"]:focus, #btnToggleCore[primary="true"]:focus { border-color: %2; }
    #btnConfigureServer:disabled, #btnChangeAddress:disabled, #btnToggleCore:disabled,
    #btnToggleCore[primary="true"]:disabled {
      background: %1; color: %9; border-color: %4;
    }
  )")
      .arg(back.name(), text.name(), mixColors(text, back, 0.35).name(), mixColors(text, back, 0.87).name())
      .arg(accent.name(), mixColors(text, back, 0.98).name(), isDarkMode() ? "#10203f" : "#ffffff")
      .arg(mixColors(accent, text, 0.15).name(), mixColors(text, back, 0.55).name());
}
} // namespace deskflow::gui

inline QFont fixedFont()
{
#if defined(Q_OS_WIN)
  QFont f({"Hack", "Liberation Mono", "Monospace", "Andale Mono"});
  f.setStyleHint(QFont::Monospace);
#else
  QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
#endif

#if defined(Q_OS_MACOS)
  f.setPointSize(12);
#endif
  return f;
}
