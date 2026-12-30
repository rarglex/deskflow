/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QtGlobal>

namespace deskflow::filetransfer {

#if defined(Q_OS_WIN)
//! Owns a token of the logged in user, whose desktop we are on
class UserToken
{
public:
  UserToken();
  UserToken(UserToken const &) = delete;
  UserToken(UserToken &&) = delete;
  ~UserToken();

  UserToken &operator=(UserToken const &) = delete;
  UserToken &operator=(UserToken &&) = delete;

  //! True if we run as SYSTEM, and so are not the user already
  static bool isNeeded();

  //! Null if we could not get it
  void *get() const
  {
    return m_token;
  }

private:
  void *m_token = nullptr;
};
#endif

//! Act as the logged in user while in scope
/*!
On Windows the core usually runs as a service with the SYSTEM account, which can read every file
of every user. While an object of this class exists, the current thread has the permissions of the
user whose desktop we are on instead. Does nothing when we already run as the user.
*/
class ScopedUserIdentity
{
public:
  ScopedUserIdentity();
  ScopedUserIdentity(ScopedUserIdentity const &) = delete;
  ScopedUserIdentity(ScopedUserIdentity &&) = delete;
  ~ScopedUserIdentity();

  ScopedUserIdentity &operator=(ScopedUserIdentity const &) = delete;
  ScopedUserIdentity &operator=(ScopedUserIdentity &&) = delete;

  //! False if we could not become the user, in which case no file may be touched
  bool isValid() const
  {
    return m_valid;
  }

private:
  bool m_valid = false;
  bool m_impersonating = false;
};

} // namespace deskflow::filetransfer
