#pragma once
#include <optional>
#include <string>

class RedisClient;

// 会话管理：登录后生成随机 sessionId，把 session:<id> -> username 存到 Redis。
class SessionManager {
public:
    SessionManager(RedisClient* redis, int ttlSec);

    // 失败时返回空字符串。
    std::string createSession(const std::string& username);
    std::optional<std::string> getUsername(const std::string& sessionId);
    void destroySession(const std::string& sessionId);

private:
    static std::string makeRandomId();
    RedisClient* redis_;
    int ttlSec_;
};
