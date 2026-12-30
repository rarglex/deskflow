/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/FileTransferStatus.h"

#include <QElapsedTimer>
#include <QObject>

namespace deskflow::gui {

//! Decides what the user should know about files being copied
class FileTransferMonitor : public QObject
{
  Q_OBJECT

public:
  using Status = deskflow::core::FileTransferStatus;

  using QObject::QObject;

  void update(const Status &status);

  //! The core is not running any more
  void reset();

  static QString errorText(deskflow::core::FileTransferError error);

Q_SIGNALS:
  //! A copy that is taking a while, \p percent is from 0 to 100
  void progressChanged(const QString &text, int percent);

  //! There is no copy going on
  void ended();

  void notice(const QString &text, bool isWarning);

private:
  static bool isLarge(const Status &status);

  QElapsedTimer m_elapsed;
};

} // namespace deskflow::gui
