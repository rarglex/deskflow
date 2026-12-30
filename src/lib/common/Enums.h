/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
 * SPDX-FileCopyrightText: (C) 2010 - 2018, 2024 - 2025 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2002 - 2007 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>

namespace deskflow::client {
Q_NAMESPACE
enum class ErrorType : uint8_t
{
  NoError,
  AlreadyConnected,
  HostnameError,
  GenericError
};
Q_ENUM_NS(ErrorType)
} // namespace deskflow::client

namespace deskflow::core {
Q_NAMESPACE

enum class ProcessState
{
  Starting,
  Started,
  Stopping,
  Stopped,
  RetryPending
};
Q_ENUM_NS(ProcessState)

enum class ConnectionState
{
  Disconnected,
  Connecting,
  Connected,
  Listening
};
Q_ENUM_NS(ConnectionState)

enum class ConnectionRefusal
{
  IncompatibleVersion,
  AlreadyConnected,
  UnknownClient,
  ProtocolError
};
Q_ENUM_NS(ConnectionRefusal)

enum class FileTransferState
{
  Started,
  Progress,
  Finished,
  Failed
};
Q_ENUM_NS(FileTransferState)

// The numbers are part of the network protocol
enum class FileTransferError : uint8_t
{
  Unknown = 0,
  Cancelled = 1,
  Replaced = 2,
  TooLarge = 3,
  TooManyFiles = 4,
  NoDiskSpace = 5,
  NameNotAllowed = 6,
  CannotRead = 7,
  CannotWrite = 8,
  Damaged = 9,
  TurnedOff = 10,
  ConnectionLost = 11,
  CannotPaste = 12
};
Q_ENUM_NS(FileTransferError)

} // namespace deskflow::core
