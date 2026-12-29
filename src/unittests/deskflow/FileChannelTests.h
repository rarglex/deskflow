/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "base/Log.h"

#include <QTemporaryDir>
#include <QTest>

#include <memory>

class FileChannelTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void init();
  void send_arrivesComplete_data();
  void send_arrivesComplete();
  void send_twice_lastOneArrives();
  void send_unusableItem_offersNothing_data();
  void send_unusableItem_offersNothing();
  void send_noConfirmation_stopsAtWindow();
  void send_fileShrinks_isCancelled();
  void receive_unsafeName_isRejected_data();
  void receive_unsafeName_isRejected();
  void receive_tooLarge_isRejected();
  void receive_severalFiles_isRejected();
  void receive_noHandler_isRejected();
  void receive_wrongDigest_leavesNothing();
  void receive_cancelled_leavesNothing();
  void receive_connectionLost_leavesNothing();
  void receive_misbehavingSender_isDisconnected_data();
  void receive_misbehavingSender_isDisconnected();
  void incomingFile_existingName_isNotOverwritten();
  void removeOldReceivedFiles_onlyOldOnes();

private:
  QString makeFile(const QByteArray &content, const QString &name = QStringLiteral("a.bin"));
  QStringList receivedItems() const;

  Log m_log;
  std::unique_ptr<QTemporaryDir> m_dir;
  QString m_root;
};
