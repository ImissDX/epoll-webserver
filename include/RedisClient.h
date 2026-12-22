#pragma once
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// 极简 Redis 客户端（手写 RESP 协议，只实现字符串/整数应答）。
// 内部持有一个 socket 和一把互斥锁，供多个工作线程串行使用。
class RedisClient {
public:
    RedisClient(std::string host, int port, std::string password = "", int timeoutMs = 2000);
    ~RedisClient();

    RedisClient(const RedisClient&) = delete;
    RedisClient& operator=(const RedisClient&) = delete;

    bool init(std::string& err);
    void close();

    std::optional<std::string> get(const std::string& key);
    bool set(const std::string& key, const std::string& value, int ttlSec = 0);
    bool del(const std::string& key);
    bool expire(const std::string& key, int ttlSec);

private:
    struct Reply {
        char type = 0;   // '+' '-' ':' '$'
        std::string str;
        bool isNil = false;
    };

    bool ensureConnectedLocked(std::string& err);
    bool sendAllLocked(const std::string& data);
    bool readLineLocked(std::string& line);
    bool readExactLocked(std::string& out, size_t n);
    bool readReplyLocked(Reply& reply);
    bool executeLocked(const std::vector<std::string>& args, Reply& reply);
    void closeLocked();
    void compactLocked();

    std::string host_;
    int port_ = 6379;
    std::string password_;
    int timeoutMs_ = 2000;
    int fd_ = -1;
    std::string inBuf_;
    size_t inPos_ = 0;
    std::mutex mtx_;
};
