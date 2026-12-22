#include "SessionManager.h"
#include "RedisClient.h"
#include <chrono>
#include <cstdio>
#include <random>

SessionManager::SessionManager(RedisClient* redis, int ttlSec)
    : redis_(redis), ttlSec_(ttlSec > 0 ? ttlSec : 86400) {}

std::string SessionManager::makeRandomId() {
    // 生产环境建议直接读 /dev/urandom；这里用 random_device 混合时间。
    static thread_local std::mt19937_64 gen(
        static_cast<uint64_t>(std::random_device{}()) ^
        static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    std::string id;
    id.reserve(64);
    char buf[17];
    for (int i = 0; i < 4; ++i) {
        std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(gen()));
        id += buf;
    }
    return id;
}

std::string SessionManager::createSession(const std::string& username) {
    if (!redis_) return "";
    std::string sid = makeRandomId();
    if (!redis_->set("session:" + sid, username, ttlSec_)) return "";
    return sid;
}

std::optional<std::string> SessionManager::getUsername(const std::string& sessionId) {
    if (!redis_ || sessionId.empty()) return std::nullopt;
    std::string key = "session:" + sessionId;
    auto user = redis_->get(key);
    if (!user) return std::nullopt;
    redis_->expire(key, ttlSec_);  // 滑动过期：活跃会话自动续期
    return user;
}

void SessionManager::destroySession(const std::string& sessionId) {
    if (!redis_ || sessionId.empty()) return;
    redis_->del("session:" + sessionId);
}
