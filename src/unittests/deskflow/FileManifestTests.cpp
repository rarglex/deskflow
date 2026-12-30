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
  const std::vector<FileEntry> entries = {
      {"a.txt", 0}, {"carpeta", 0, true}, {"dentro", 0, true, 1}, {"año ñandú.txt", 0x123456789abcULL, false, 2}
  };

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
  QTest::newRow("name longer than data") << valid.left(17) + QByteArray::fromHex("000000ff") + "a.txt";
  QTest::newRow("huge name") << valid.left(17) + QByteArray::fromHex("ffffffff") + "a.txt";
  QTest::newRow("name too long") << QByteArray::fromStdString(encodeManifest({{std::string(256, 'a'), 5}}));

  const auto invalid = [](const char *title, const std::vector<FileEntry> &entries) {
    QTest::newRow(title) << QByteArray::fromStdString(encodeManifest(entries));
  };
  invalid("parent of itself", {{"a", 0, true, 0}});
  invalid("parent comes later", {{"a", 0, false, 1}, {"b", 0, true}});
  invalid("parent is a file", {{"a", 0}, {"b", 0, false, 0}});
  invalid("directory with a size", {{"a", 1, true}});
  invalid("sizes too large to add", {{"a", UINT64_MAX}, {"b", 1}});
  std::vector<FileEntry> deep = {{"a", 0, true}};
  for (uint32_t i = 0; i <= kMaxDepth; ++i) {
    deep.push_back({"a", 0, true, i});
  }
  invalid("too deep", deep);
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
  QTest::newRow("backwards") << QByteArray("a\xe2\x80\xaetxt.exe") << QStringLiteral("a_txt.exe");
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

void FileManifestTests::windowsFileName_data()
{
  QTest::addColumn<QString>("name");
  QTest::addColumn<QString>("expected");

  const auto row = [](const char *title, const QString &name, const QString &expected) {
    QTest::newRow(title) << name << expected;
  };
  row("plain", QStringLiteral("report.txt"), QStringLiteral("report.txt"));
  row("unicode", QStringLiteral("año ñandú 😀.txt"), QStringLiteral("año ñandú 😀.txt"));
  row("not allowed", QStringLiteral("10:30 \"a\"<b>|c?*.txt"), QStringLiteral("10_30 _a__b__c__.txt"));
  row("stream", QStringLiteral("file.txt:hidden"), QStringLiteral("file.txt_hidden"));
  row("separators", QStringLiteral("..\\a/b"), QStringLiteral(".._a_b"));
  row("dot at the end", QStringLiteral("report. ."), QStringLiteral("report"));
  row("only dots", QStringLiteral("..."), QStringLiteral("_"));
  row("hidden", QStringLiteral(".profile"), QStringLiteral(".profile"));
  row("device", QStringLiteral("CON"), QStringLiteral("_CON"));
  row("device in lower case", QStringLiteral("nul.tar.gz"), QStringLiteral("_nul.tar.gz"));
  row("device with a space", QStringLiteral("com1 .txt"), QStringLiteral("_com1 .txt"));
  row("device with superscript", QStringLiteral("LPT\u00b2"), QStringLiteral("_LPT\u00b2"));
  row("device after trimming", QStringLiteral("aux."), QStringLiteral("_aux"));
  row("not a device", QStringLiteral("console.txt"), QStringLiteral("console.txt"));
  row("long", QString(60, u'a') + QStringLiteral(".txt"), QString(46, u'a') + QStringLiteral(".txt"));
  row("long without extension", QString(60, u'a'), QString(50, u'a'));
  row("long extension", QStringLiteral("a.") + QString(60, u'b'), QStringLiteral("a.") + QString(48, u'b'));
  row("long with emoji", QString(45, u'a') + QStringLiteral("😀😀.txt"), QString(45, u'a') + QStringLiteral(".txt"));
}

void FileManifestTests::windowsFileName()
{
  QFETCH(QString, name);
  QFETCH(QString, expected);
  QCOMPARE(deskflow::filetransfer::windowsFileName(name, 50), expected);
}

void FileManifestTests::numberedFileName()
{
  using deskflow::filetransfer::numberedFileName;
  QCOMPARE(numberedFileName("a.b.txt", 2), QStringLiteral("a.b (2).txt"));
  QCOMPARE(numberedFileName("a", 3), QStringLiteral("a (3)"));
  QCOMPARE(numberedFileName(".profile", 2), QStringLiteral(".profile (2)"));
  QCOMPARE(numberedFileName("%1.txt", 2), QStringLiteral("%1 (2).txt"));
}

QTEST_GUILESS_MAIN(FileManifestTests)
