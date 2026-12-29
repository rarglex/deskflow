/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileWorker.h"

#include "base/IEventQueue.h"

namespace deskflow::filetransfer {

namespace {

class TaskData : public EventData
{
public:
  explicit TaskData(FileWorker::Task task) : m_task(std::move(task))
  {
  }

  FileWorker::Task m_task;
};

} // namespace

FileWorker::FileWorker(IEventQueue *events) : m_events(events)
{
  m_events->addHandler(EventTypes::FileTransferTask, this, [](const Event &event) {
    static_cast<TaskData *>(event.getDataObject())->m_task();
  });
  m_thread = std::thread([this] { main(); });
}

FileWorker::~FileWorker()
{
  {
    std::scoped_lock lock{m_mutex};
    m_stop = true;
    m_tasks.clear();
  }
  m_wake.notify_one();
  m_thread.join();
  m_events->removeHandler(EventTypes::FileTransferTask, this);
}

void FileWorker::run(Task task)
{
  {
    std::scoped_lock lock{m_mutex};
    m_tasks.push_back(std::move(task));
  }
  m_wake.notify_one();
}

void FileWorker::runInEventLoop(Task task)
{
  m_events->addEvent(Event(EventTypes::FileTransferTask, this, new TaskData(std::move(task))));
}

void FileWorker::main()
{
  std::unique_lock lock{m_mutex};
  while (true) {
    m_wake.wait(lock, [this] { return m_stop || !m_tasks.empty(); });
    if (m_stop) {
      return;
    }
    auto task = std::move(m_tasks.front());
    m_tasks.pop_front();
    lock.unlock();
    task();
    task = nullptr;
    lock.lock();
  }
}

} // namespace deskflow::filetransfer
