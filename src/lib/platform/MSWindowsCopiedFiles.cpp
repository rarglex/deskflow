/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/MSWindowsCopiedFiles.h"

#include <ShellAPI.h>
#include <UserEnv.h>

#include <cstddef>
#include <cstdlib>
#include <memory>

namespace deskflow::platform {

namespace {

constexpr ULONGLONG kProcessTimeoutMs = 3000;
constexpr size_t kMaxOutputSize = 1024 * 1024;

struct HandleCloser
{
  void operator()(HANDLE handle) const
  {
    CloseHandle(handle);
  }
};
using UniqueHandle = std::unique_ptr<void, HandleCloser>;

std::string toUtf8(const std::wstring &text)
{
  const auto length = static_cast<int>(text.size());
  const int size =
      WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
  std::string result(size > 0 ? size : 0, '\0');
  if (size > 0) {
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, result.data(), size, nullptr, nullptr);
  }
  return result;
}

// reads until the process ends, false if it takes too long or writes too much
bool readOutput(HANDLE pipe, HANDLE process, std::string &output)
{
  const auto deadline = GetTickCount64() + kProcessTimeoutMs;
  while (GetTickCount64() < deadline && output.size() < kMaxOutputSize) {
    // the order matters, there can be output left after the process ended
    const bool ended = WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
    DWORD available = 0;
    if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
      return true;
    }
    if (available > 0) {
      char buffer[4096];
      DWORD count = 0;
      if (!ReadFile(pipe, buffer, sizeof(buffer), &count, nullptr)) {
        return true;
      }
      output.append(buffer, count);
    } else if (ended) {
      return true;
    } else {
      WaitForSingleObject(process, 10);
    }
  }
  return false;
}

} // namespace

std::vector<std::string> copiedFilesOnOpenClipboard()
{
  if (!IsClipboardFormatAvailable(CF_HDROP) || IsClipboardFormatAvailable(CF_DIB)) {
    return {};
  }

  const auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
  if (drop == nullptr) {
    return {};
  }

  std::vector<std::string> files;
  const UINT count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
  for (UINT i = 0; i < count; ++i) {
    std::wstring path(DragQueryFileW(drop, i, nullptr, 0), L'\0');
    if (path.empty() || DragQueryFileW(drop, i, path.data(), static_cast<UINT>(path.size()) + 1) == 0) {
      return {};
    }
    auto utf8 = toUtf8(path);
    if (utf8.empty()) {
      return {};
    }
    files.push_back(std::move(utf8));
  }
  return files;
}

int printCopiedFiles()
{
  // another application can have it open for a moment
  bool open = false;
  for (int i = 0; i < 20 && !open; ++i) {
    if (i > 0) {
      Sleep(10);
    }
    open = OpenClipboard(nullptr) != 0;
  }
  if (!open) {
    return EXIT_FAILURE;
  }
  const auto files = copiedFilesOnOpenClipboard();
  CloseClipboard();

  std::string output;
  for (const auto &file : files) {
    output.append(file.c_str(), file.size() + 1);
  }
  const auto stdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
  for (size_t written = 0; written < output.size();) {
    DWORD count = 0;
    if (!WriteFile(stdOutput, output.data() + written, static_cast<DWORD>(output.size() - written), &count, nullptr)) {
      return EXIT_FAILURE;
    }
    written += count;
  }
  return EXIT_SUCCESS;
}

std::vector<std::string> readCopiedFilesFromProcess(HANDLE userToken, std::wstring command, DWORD &error)
{
  error = ERROR_SUCCESS;
  const auto fail = [&error](DWORD code) {
    error = code;
    return std::vector<std::string>();
  };

  HANDLE readEnd = nullptr;
  HANDLE writeEnd = nullptr;
  if (!CreatePipe(&readEnd, &writeEnd, nullptr, 0)) {
    return fail(GetLastError());
  }
  const UniqueHandle reader(readEnd);
  UniqueHandle writer(writeEnd);
  if (!SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
    return fail(GetLastError());
  }

  // the process of the user must not inherit any other handle of ours
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
  std::vector<std::byte> buffer(size);
  auto *attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
  if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size)) {
    return fail(GetLastError());
  }
  const std::unique_ptr<_PROC_THREAD_ATTRIBUTE_LIST, decltype(&DeleteProcThreadAttributeList)> attributesOwner(
      attributes, &DeleteProcThreadAttributeList
  );
  if (!UpdateProcThreadAttribute(
          attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &writeEnd, sizeof(writeEnd), nullptr, nullptr
      )) {
    return fail(GetLastError());
  }

  LPVOID environment = nullptr;
  if (!CreateEnvironmentBlock(&environment, userToken, FALSE)) {
    return fail(GetLastError());
  }

  wchar_t desktop[] = L"winsta0\\Default";
  STARTUPINFOEXW startup = {};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.lpDesktop = desktop;
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdOutput = writeEnd;
  startup.lpAttributeList = attributes;

  PROCESS_INFORMATION info = {};
  const DWORD flags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT;
  const BOOL created = CreateProcessAsUserW(
      userToken, nullptr, command.data(), nullptr, nullptr, TRUE, flags, environment, nullptr, &startup.StartupInfo,
      &info
  );
  const auto createError = GetLastError();
  DestroyEnvironmentBlock(environment);
  if (!created) {
    return fail(createError);
  }
  const UniqueHandle process(info.hProcess);
  const UniqueHandle thread(info.hThread);
  writer.reset();

  std::string output;
  if (!readOutput(readEnd, info.hProcess, output)) {
    TerminateProcess(info.hProcess, EXIT_FAILURE);
    return fail(ERROR_TIMEOUT);
  }

  // incomplete output has no null character at its end, and is of no use
  std::vector<std::string> files;
  size_t begin = 0;
  for (auto end = output.find('\0'); end != std::string::npos; end = output.find('\0', begin)) {
    files.push_back(output.substr(begin, end - begin));
    begin = end + 1;
  }
  if (begin != output.size()) {
    return fail(ERROR_INVALID_DATA);
  }
  return files;
}

} // namespace deskflow::platform
