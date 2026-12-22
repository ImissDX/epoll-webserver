#include "TimerManager.h"
#include "Logger.h"
#include "Util.h"
#include <algorithm>

TimerManager::TimerManager(Callback callback, int checkIntervalMs)
    : callback_(std::move(callback)), checkIntervalMs_(std::max(checkIntervalMs, 100)) {}

TimerManager::~TimerManager() {
    stop();
}

void TimerManager::setCallback(Callback callback) {
    std::lock_guard<std::mutex> lock(mtx_);
    callback_ = std::move(callback);
}

void TimerManager::start() {
    std::lock_guard<std::mutex> lock(mtx_);
    if (thread_.joinable()) return;
    stop_ = false;
    thread_ = std::thread(&TimerManager::runLoop, this);
}

void TimerManager::stop() {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (!thread_.joinable()) return;
        stop_ = true;
    }
    cv_.notify_all();
    thread_.join();
}

void TimerManager::addOrRefresh(uint64_t connId, int timeoutSec) {
    const int64_t expireAt = util::steadyNowMs() + static_cast<int64_t>(timeoutSec) * 1000;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        // 惰性删除：不修改堆里旧项，只更新 map，旧项到期时比对不一致直接丢弃。
        latestExpire_[connId] = expireAt;
        heap_.push(Entry{expireAt, connId});
    }
    cv_.notify_one();
}

void TimerManager::cancel(uint64_t connId) {
    std::lock_guard<std::mutex> lock(mtx_);
    latestExpire_.erase(connId);
}

void TimerManager::runLoop() {
    std::unique_lock<std::mutex> lock(mtx_);
    while (!stop_) {
        const int64_t now = util::steadyNowMs();
        // 清理所有已到期项
        while (!heap_.empty() && heap_.top().expireAtMs <= now) {
            Entry e = heap_.top();
            heap_.pop();
            auto it = latestExpire_.find(e.connId);
            if (it == latestExpire_.end() || it->second != e.expireAtMs) {
                continue;  // 已被取消，或被刷新过（惰性删除旧项）
            }
            latestExpire_.erase(it);
            Callback cb = callback_;
            lock.unlock();
            if (cb) {
                try {
                    cb(e.connId);
                } catch (...) {
                    LOG_ERROR("timer callback threw exception");
                }
            }
            lock.lock();
        }

        if (stop_) break;
        if (heap_.empty()) {
            cv_.wait(lock, [this] { return stop_ || !heap_.empty(); });
        } else {
            const int64_t waitMs =
                std::min<int64_t>(heap_.top().expireAtMs - util::steadyNowMs(), checkIntervalMs_);
            cv_.wait_for(lock, std::chrono::milliseconds(std::max<int64_t>(waitMs, 1)),
                         [this] { return stop_; });
        }
    }
}
