/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/ScopedUserIdentity.h"

#include "base/Log.h"

#include <QtGlobal>

#if defined(Q_OS_WIN)
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <WtsApi32.h>

#include <cstddef>
#include <exception>
#endif

namespace deskflow::filetransfer {

#if defined(Q_OS_WIN)

namespace {

enum class Account
{
  Unknown,
  User,
  System
};

Account processAccount()
{
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
    return Account::Unknown;
  }
  alignas(TOKEN_USER) std::byte buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
  DWORD size = 0;
  const auto ok = GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size);
  CloseHandle(token);
  if (!ok) {
    return Account::Unknown;
  }
  const auto *user = reinterpret_cast<const TOKEN_USER *>(buffer);
  return IsWellKnownSid(user->User.Sid, WinLocalSystemSid) ? Account::System : Account::User;
}

} // namespace

ScopedUserIdentity::ScopedUserIdentity()
{
  static const auto account = processAccount();
  if (account != Account::System) {
    m_valid = account == Account::User;
    return;
  }

  // the watchdog starts us in the session of the active user
  DWORD session = 0;
  HANDLE token = nullptr;
  if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) || !WTSQueryUserToken(session, &token)) {
    LOG_WARN("cannot get the identity of the user, error=%lu", GetLastError());
    return;
  }
  m_impersonating = ImpersonateLoggedOnUser(token) != 0;
  if (!m_impersonating) {
    LOG_WARN("cannot act as the user, error=%lu", GetLastError());
  }
  CloseHandle(token);
  m_valid = m_impersonating;
}

ScopedUserIdentity::~ScopedUserIdentity()
{
  // going on with the wrong identity would be worse than stopping
  if (m_impersonating && !RevertToSelf()) {
    LOG_CRIT("cannot stop acting as the user, error=%lu", GetLastError());
    std::terminate();
  }
}

#else

ScopedUserIdentity::ScopedUserIdentity() : m_valid(true)
{
}

ScopedUserIdentity::~ScopedUserIdentity() = default;

#endif

} // namespace deskflow::filetransfer
