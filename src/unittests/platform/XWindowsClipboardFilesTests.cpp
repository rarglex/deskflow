/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "XWindowsClipboardFilesTests.h"

#include "platform/XWindowsClipboard.h"
#include "platform/XWindowsUtil.h"

#include <X11/Xatom.h>

#include <atomic>
#include <memory>
#include <thread>

namespace {

// a clipboard with its own connection, as if it was in another application
class Application
{
public:
  Application() : m_display(XOpenDisplay(nullptr))
  {
    if (m_display != nullptr) {
      m_window = XCreateSimpleWindow(m_display, DefaultRootWindow(m_display), 0, 0, 1, 1, 0, 0, 0);
      XSelectInput(m_display, m_window, PropertyChangeMask);
      m_clipboard = std::make_unique<XWindowsClipboard>(m_display, m_window, kClipboardClipboard);
    }
  }

  ~Application()
  {
    stop();
    m_clipboard.reset();
    if (m_display != nullptr) {
      XCloseDisplay(m_display);
    }
  }

  bool isValid() const
  {
    return m_display != nullptr;
  }

  bool open()
  {
    return m_clipboard->open(XWindowsUtil::getCurrentTime(m_display, m_window));
  }

  // answer the requests of other applications
  void serve()
  {
    m_running = true;
    m_thread = std::thread([this] {
      while (m_running) {
        while (XPending(m_display) > 0) {
          XEvent event;
          XNextEvent(m_display, &event);
          if (event.type == SelectionRequest) {
            const auto &request = event.xselectionrequest;
            m_clipboard->addRequest(request.owner, request.requestor, request.target, request.time, request.property);
            XFlush(m_display);
          }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    });
  }

  void stop()
  {
    m_running = false;
    if (m_thread.joinable()) {
      m_thread.join();
    }
  }

  XWindowsClipboard &clipboard()
  {
    return *m_clipboard;
  }

  Display *display()
  {
    return m_display;
  }

private:
  Display *m_display;
  Window m_window = 0;
  std::unique_ptr<XWindowsClipboard> m_clipboard;
  std::atomic<bool> m_running = false;
  std::thread m_thread;
};

} // namespace

void XWindowsClipboardFilesTests::initTestCase()
{
  m_arch.init();
}

void XWindowsClipboardFilesTests::files_readByAnotherApplication()
{
  Application owner;
  Application reader;
  if (!owner.isValid() || !reader.isValid()) {
    QSKIP("needs an X server");
  }
  const std::vector<std::string> files = {"/tmp/año ñandú 😀 100% #1?.txt", "/tmp/two\nlines"};

  QVERIFY(owner.open());
  QVERIFY(owner.clipboard().empty());
  owner.clipboard().addFiles(files);
  owner.clipboard().add(IClipboard::Format::Text, "/tmp/two");
  QVERIFY(owner.clipboard().getFiles().empty());
  owner.clipboard().close();
  owner.serve();

  QVERIFY(reader.open());
  QVERIFY(reader.clipboard().getFiles() == files);

  // the path is of no use on the other computer
  QVERIFY(!reader.clipboard().has(IClipboard::Format::Text));
  reader.clipboard().close();
}

void XWindowsClipboardFilesTests::files_replacedByText()
{
  Application owner;
  Application reader;
  if (!owner.isValid() || !reader.isValid()) {
    QSKIP("needs an X server");
  }

  QVERIFY(owner.open());
  QVERIFY(owner.clipboard().empty());
  owner.clipboard().addFiles({"/tmp/a"});
  QVERIFY(owner.clipboard().empty());
  owner.clipboard().add(IClipboard::Format::Text, "text");
  owner.clipboard().close();
  owner.serve();

  QVERIFY(reader.open());
  QVERIFY(reader.clipboard().getFiles().empty());
  QCOMPARE(reader.clipboard().get(IClipboard::Format::Text), std::string("text"));
  reader.clipboard().close();
}

QTEST_GUILESS_MAIN(XWindowsClipboardFilesTests)
