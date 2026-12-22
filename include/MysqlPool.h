#pragma once
#include <condition_variable>
#include <mysql.h>
#include <mutex>
#include <queue>
#include <string>

// MySQL 连接池：启动时预创建连接，RAII 守卫自动归还。
class MysqlPool {
public:
    struct Config {
        std::string host = "127.0.0.1";
        int port = 3306;
        std::string user;
        std::string password;
        std::string database;
        int poolSize = 8;
    };

    // 进程启动时调用一次；进程退出前调用 globalEnd。
    static bool globalInit();
    static void globalEnd();

    explicit MysqlPool(const Config& cfg);
    ~MysqlPool();

    MysqlPool(const MysqlPool&) = delete;
    MysqlPool& operator=(const MysqlPool&) = delete;

    bool init(std::string& err);
    void close();

    class ConnGuard {
    public:
        ConnGuard(MysqlPool* pool, MYSQL* conn);
        ~ConnGuard();
        ConnGuard(const ConnGuard&) = delete;
        ConnGuard& operator=(const ConnGuard&) = delete;
        ConnGuard(ConnGuard&& other) noexcept;
        ConnGuard& operator=(ConnGuard&& other) noexcept;
        MYSQL* get() const { return conn_; }
        explicit operator bool() const { return conn_ != nullptr; }
    private:
        MysqlPool* pool_ = nullptr;
        MYSQL* conn_ = nullptr;
    };

    ConnGuard acquire();
    void release(MYSQL* conn);

private:
    MYSQL* createConnection(std::string& err);
    Config cfg_;
    std::mutex mtx_;
    std::condition_variable cv_;
    std::queue<MYSQL*> idle_;
    bool stop_ = false;
};
