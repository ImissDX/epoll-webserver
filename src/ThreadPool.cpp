#include "ThreadPool.h"
#include "Logger.h"
#include <algorithm>

ThreadPool::ThreadPool(size_t threadCount, size_t queueCapacity, Hook onThreadStart,
                       Hook onThreadExit)
    : capacity_(std::max<size_t>(queueCapacity, 1)),
      onThreadStart_(std::move(onThreadStart)),
      onThreadExit_(std::move(onThreadExit)) {
    threadCount = std::max<size_t>(threadCount, 1);
    workers_.reserve(threadCount);
    for (size_t i = 0; i < threadCount; ++i) {
        workers_.emplace_back(&ThreadPool::workerLoop, this);
    }
}

ThreadPool::~ThreadPool() {
    stop();
}

bool ThreadPool::submit(Task task) {
    if (!task) return false;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stop_ || tasks_.size() >= capacity_) return false;
        tasks_.push(std::move(task));
    }
    cv_notEmpty_.notify_one();
    return true;
}

size_t ThreadPool::queueSize() const {
    std::lock_guard<std::mutex> lock(mtx_);
    return tasks_.size();
}

void ThreadPool::stop() {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stop_) return;
        stop_ = true;
    }
    cv_notEmpty_.notify_all();
    cv_notFull_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
}

void ThreadPool::workerLoop() {
    if (onThreadStart_) onThreadStart_();
    LOG_DEBUG("worker thread started, tid=" << std::this_thread::get_id());

    for (;;) {
        Task task;
        {
            std::unique_lock<std::mutex> lock(mtx_);
            // stop_ 置位但队列里还有任务时也要执行完（优雅停机）
            cv_notEmpty_.wait(lock, [this] { return stop_ || !tasks_.empty(); });
            if (tasks_.empty()) break;  // 此时 stop_ 必为 true
            task = std::move(tasks_.front());
            tasks_.pop();
            cv_notFull_.notify_one();
        }
        try {
            task();
        } catch (const std::exception& e) {
            LOG_ERROR("worker task threw std::exception: " << e.what());
        } catch (...) {
            LOG_ERROR("worker task threw unknown exception");
        }
    }

    LOG_DEBUG("worker thread exiting, tid=" << std::this_thread::get_id());
    if (onThreadExit_) onThreadExit_();
}
