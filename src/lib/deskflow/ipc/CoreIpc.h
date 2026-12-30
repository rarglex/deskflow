/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/Enums.h"

#include <QString>

void ipcSendToClient(const QString &command, const QString &args = "");

//! Like ipcSendToClient(), but the message is lost if there is no client
/*!
For what makes no sense later, and could pile up.
*/
void ipcSendIfConnected(const QString &command, const QString &args);

void ipcSendConnectionState(deskflow::core::ConnectionState state);
