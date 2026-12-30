/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <functional>

//! Starts the application when the user signs in to this computer
/*!
The system holds the state, not our settings, because the user can also
change it there.
*/
namespace deskflow::gui::autostart {

//! Command line option used when the system starts the application
inline constexpr auto kBackgroundOption = "background";

bool isSupported();
bool isEnabled();

//! \p onFailed is called later if the system answers later, or never
void setEnabled(bool enabled, const std::function<void()> &onFailed);

//! Waits a few seconds until the desktop can show a tray icon
/*!
Qt looks for the tray only once, so call this before creating the icon.
*/
void waitForTray();

} // namespace deskflow::gui::autostart
