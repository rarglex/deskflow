/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileManifestTests.h"

#include "deskflow/filetransfer/FileManifest.h"

using namespace deskflow::filetransfer;

void FileManifestTests::manifest_roundTrip()
{
  const std::vector<FileEntry> entries = {{"a.txt", 0}, {"año ñandú.txt", 0x123456789abcULL}};

  const auto decoded = decodeManifest(encodeManifest(entries));

  QVERIFY(decoded.has_value());
  QVERIFY(*decoded == entries);
}

void FileManifestTests::manifest_malformed_isRejected_data()
{
  QTest::addColumn<QByteArray>("data");

  const auto valid = QByteArray::fromStdString(encodeManifest({{"a.txt", 5}}));
  auto count = [&valid](const char *bytes) { return QByteArray::fromHex(bytes) + valid.mid(4); };
  auto type = valid;
  type[4] = 9;

  QTest::newRow("empty") << QByteArray();
  QTest::newRow("no entries") << QByteArray(4, '\0');
  QTest::newRow("cut short") << valid.chopped(1);
  QTest::newRow("trailing data") << valid + 'x';
  QTest::newRow("more entries than data") << count("00000002");
  QTest::newRow("huge count") << count("ffffffff");
  QTest::newRow("unknown type") << type;
  QTest::newRow("name longer than data") << valid.left(13) + QByteArray::fromHex("000000ff") + "a.txt";
  QTest::newRow("huge name") << valid.left(13) + QByteArray::fromHex("ffffffff") + "a.txt";
  QTest::newRow("name too long") << QByteArray::fromStdString(encodeManifest({{std::string(256, 'a'), 5}}));
}

void FileManifestTests::manifest_malformed_isRejected()
{
  QFETCH(QByteArray, data);
  QVERIFY(!decodeManifest(data.toStdString()).has_value());
}

void FileManifestTests::safeFileName_accepted_data()
{
  QTest::addColumn<QByteArray>("name");
  QTest::addColumn<QString>("expected");

  QTest::newRow("plain") << QByteArray("report.txt") << QStringLiteral("report.txt");
  QTest::newRow("unicode") << QByteArray("año ñandú 😀.txt") << QStringLiteral("año ñandú 😀.txt");
  QTest::newRow("hidden") << QByteArray(".profile") << QStringLiteral(".profile");
  QTest::newRow("dots inside") << QByteArray("a..b") << QStringLiteral("a..b");
  QTest::newRow("three dots") << QByteArray("...") << QStringLiteral("...");
  QTest::newRow("colon") << QByteArray("10:30.txt") << QStringLiteral("10:30.txt");
  QTest::newRow("line break") << QByteArray("a\nb") << QStringLiteral("a_b");
}

void FileManifestTests::safeFileName_accepted()
{
  QFETCH(QByteArray, name);
  QFETCH(QString, expected);
  const auto result = safeFileName(name.toStdString());
  QVERIFY(result.has_value());
  QCOMPARE(*result, expected);
}

void FileManifestTests::safeFileName_rejected_data()
{
  QTest::addColumn<QByteArray>("name");

  QTest::newRow("empty") << QByteArray("");
  QTest::newRow("current directory") << QByteArray(".");
  QTest::newRow("parent directory") << QByteArray("..");
  QTest::newRow("absolute") << QByteArray("/etc/passwd");
  QTest::newRow("parent") << QByteArray("../evil");
  QTest::newRow("parent inside") << QByteArray("a/../../evil");
  QTest::newRow("subdirectory") << QByteArray("a/b");
  QTest::newRow("windows parent") << QByteArray("..\\evil");
  QTest::newRow("windows absolute") << QByteArray("C:\\evil");
  QTest::newRow("windows drive") << QByteArray("c:evil");
  QTest::newRow("network") << QByteArray("\\\\server\\share");
  QTest::newRow("null") << QByteArray("a\0b", 3);
  QTest::newRow("bad utf-8") << QByteArray("a\xff");
  QTest::newRow("overlong slash") << QByteArray(
      "..\xc0\xaf"
      "evil"
  );
  QTest::newRow("too long") << QByteArray(256, 'a');
}

void FileManifestTests::safeFileName_rejected()
{
  QFETCH(QByteArray, name);
  QVERIFY(!safeFileName(name.toStdString()).has_value());
}

QTEST_GUILESS_MAIN(FileManifestTests)
