/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

class IEventQueue;

namespace deskflow::filetransfer {

//! Thread for the work that waits for the disk
/*!
The thread that moves the mouse must never wait for a disk, so reading and writing files happens
here, one task at a time and in order.
*/
class FileWorker
{
public:
  using Task = std::function<void()>;

  explicit FileWorker(IEventQueue *events);
  FileWorker(FileWorker const &) = delete;
  FileWorker(FileWorker &&) = delete;

  //! Waits for the running task, the ones that did not start are dropped
  ~FileWorker();

  FileWorker &operator=(FileWorker const &) = delete;
  FileWorker &operator=(FileWorker &&) = delete;

  //! Run a task in the worker thread
  void run(Task task);

  //! Run a task in the event loop
  /*!
  Can be called from any thread. The task does not run if the worker is gone by then.
  */
  void runInEventLoop(Task task);

private:
  void main();

  IEventQueue *m_events;
  std::mutex m_mutex;
  std::condition_variable m_wake;
  std::deque<Task> m_tasks;
  bool m_stop = false;
  std::thread m_thread;
};

} // namespace deskflow::filetransfer
