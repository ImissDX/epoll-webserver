#pragma once
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <unordered_map>
#include <vector>

// 基于最小堆的连接超时管理器。
// 所有操作线程安全：事件循环线程调用 addOrRefresh/cancel，
// 定时线程弹出超时连接后只通过回调通知事件循环线程关闭。
class TimerManager {
public:
    using Callback = std::function<void(uint64_t connId)>;

    explicit TimerManager(Callback callback = nullptr, int checkIntervalMs = 1000);
    ~TimerManager();

    TimerManager(const TimerManager&) = delete;
    TimerManager& operator=(const TimerManager&) = delete;

    void setCallback(Callback callback);
    void start();
    void stop();
    void addOrRefresh(uint64_t connId, int timeoutSec);
    void cancel(uint64_t connId);

private:
    struct Entry {
        int64_t expireAtMs;
        uint64_t connId;
    };
    struct Compare {
        bool operator()(const Entry& a, const Entry& b) const {
            return a.expireAtMs > b.expireAtMs;  // 最小堆
        }
    };

    void runLoop();
    Callback callback_;
    int checkIntervalMs_;
    std::priority_queue<Entry, std::vector<Entry>, Compare> heap_;
    // connId -> 最新到期时间，用于惰性删除（旧堆项到期时比对该表，不一致就跳过）
    std::unordered_map<uint64_t, int64_t> latestExpire_;
    std::mutex mtx_;
    std::condition_variable cv_;
    std::thread thread_;
    bool stop_ = false;
};
