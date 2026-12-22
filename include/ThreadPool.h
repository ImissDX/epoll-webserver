#pragma once
#include <condition_variable>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

// 固定大小线程池 + 有界任务队列。
// 任务入队是非阻塞的：队列满时 submit 返回 false，由调用方做背压。
class ThreadPool {
public:
    using Task = std::function<void()>;
    using Hook = std::function<void()>;

    ThreadPool(size_t threadCount, size_t queueCapacity,
               Hook onThreadStart = nullptr, Hook onThreadExit = nullptr);
    ~ThreadPool();

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // 返回 false 表示队列已满或线程池正在停止。
    bool submit(Task task);
    size_t queueSize() const;
    void stop();

private:
    void workerLoop();
    std::vector<std::thread> workers_;
    std::queue<Task> tasks_;
    mutable std::mutex mtx_;
    std::condition_variable cv_notEmpty_;
    std::condition_variable cv_notFull_;
    size_t capacity_;
    bool stop_ = false;
    Hook onThreadStart_;
    Hook onThreadExit_;
};
