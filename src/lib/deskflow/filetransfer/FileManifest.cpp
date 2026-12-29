/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileManifest.h"

#include <QStringDecoder>

namespace deskflow::filetransfer {

namespace {

// leaves room for entry types that do not exist yet, such as directories
constexpr uint8_t kEntryFile = 0;

// longest file name on the file systems we write to, in bytes
constexpr size_t kMaxNameLength = 255;

// type, size and name length
constexpr size_t kMinEntryLength = 1 + 8 + 4;

void appendInt(std::string &data, uint64_t value, int bytes)
{
  for (int i = bytes - 1; i >= 0; --i) {
    data.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
  }
}

class Reader
{
public:
  explicit Reader(const std::string &data) : m_data(data)
  {
  }

  size_t remaining() const
  {
    return m_data.size() - m_pos;
  }

  bool readInt(uint64_t &value, size_t bytes)
  {
    if (remaining() < bytes) {
      return false;
    }
    value = 0;
    for (size_t i = 0; i < bytes; ++i) {
      value = (value << 8) | static_cast<uint8_t>(m_data[m_pos++]);
    }
    return true;
  }

  bool readString(std::string &value, size_t length)
  {
    if (remaining() < length) {
      return false;
    }
    value = m_data.substr(m_pos, length);
    m_pos += length;
    return true;
  }

private:
  const std::string &m_data;
  size_t m_pos = 0;
};

} // namespace

std::string encodeManifest(const std::vector<FileEntry> &entries)
{
  std::string data;
  appendInt(data, entries.size(), 4);
  for (const auto &entry : entries) {
    appendInt(data, kEntryFile, 1);
    appendInt(data, entry.size, 8);
    appendInt(data, entry.name.size(), 4);
    data += entry.name;
  }
  return data;
}

std::optional<std::vector<FileEntry>> decodeManifest(const std::string &data)
{
  Reader reader(data);

  // check the count against the data we really have before reserving memory for it
  uint64_t count = 0;
  if (!reader.readInt(count, 4) || count == 0 || count > kMaxManifestEntries ||
      count > reader.remaining() / kMinEntryLength) {
    return std::nullopt;
  }

  std::vector<FileEntry> entries;
  entries.reserve(count);
  for (uint64_t i = 0; i < count; ++i) {
    uint64_t type = 0;
    uint64_t nameLength = 0;
    FileEntry entry;
    if (!reader.readInt(type, 1) || type != kEntryFile || !reader.readInt(entry.size, 8) ||
        !reader.readInt(nameLength, 4) || nameLength > kMaxNameLength || !reader.readString(entry.name, nameLength)) {
      return std::nullopt;
    }
    entries.push_back(std::move(entry));
  }

  if (reader.remaining() != 0) {
    return std::nullopt;
  }
  return entries;
}

std::optional<QString> safeFileName(const std::string &name)
{
  if (name.empty() || name.size() > kMaxNameLength || name == "." || name == "..") {
    return std::nullopt;
  }

  QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
  QString result = decoder.decode(QByteArrayView(name.data(), static_cast<qsizetype>(name.size())));
  if (decoder.hasError() || result.isEmpty()) {
    return std::nullopt;
  }

  // a separator of either system makes it a path, and a drive letter makes it absolute on Windows
  if (result.contains(u'/') || result.contains(u'\\') || result.contains(QChar(0)) ||
      (result.size() >= 2 && result[1] == u':' && result[0].isLetter() && result[0].unicode() < 128)) {
    return std::nullopt;
  }

  // legal on Linux, but line breaks and terminal codes in a name are only good for tricking people
  for (auto &character : result) {
    if (character.category() == QChar::Other_Control) {
      character = u'_';
    }
  }
  return result;
}

} // namespace deskflow::filetransfer
