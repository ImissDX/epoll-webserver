#include "MysqlPool.h"
#include "Logger.h"
#include <cstring>

bool MysqlPool::globalInit() {
    // 老版本 MySQL 客户端库要求进程启动时初始化线程库；新版本是空操作。
    if (mysql_library_init(0, nullptr, nullptr) != 0) {
        return false;
    }
    return true;
}

void MysqlPool::globalEnd() {
    mysql_library_end();
}

MysqlPool::MysqlPool(const Config& cfg) : cfg_(cfg) {}

MysqlPool::~MysqlPool() {
    close();
}

MYSQL* MysqlPool::createConnection(std::string& err) {
    MYSQL* conn = mysql_init(nullptr);
    if (!conn) {
        err = "mysql_init failed";
        return nullptr;
    }
    unsigned int timeoutSec = 3;
    mysql_options(conn, MYSQL_OPT_CONNECT_TIMEOUT, &timeoutSec);
    mysql_options(conn, MYSQL_OPT_READ_TIMEOUT, &timeoutSec);
    mysql_options(conn, MYSQL_OPT_WRITE_TIMEOUT, &timeoutSec);
    mysql_options(conn, MYSQL_SET_CHARSET_NAME, "utf8mb4");

    if (!mysql_real_connect(conn, cfg_.host.c_str(), cfg_.user.c_str(), cfg_.password.c_str(),
                            cfg_.database.c_str(), cfg_.port, nullptr, 0)) {
        err = std::string("mysql_real_connect failed: ") + mysql_error(conn);
        mysql_close(conn);
        return nullptr;
    }
    return conn;
}

bool MysqlPool::init(std::string& err) {
    std::lock_guard<std::mutex> lock(mtx_);
    if (stop_) {
        err = "pool already stopped";
        return false;
    }
    int n = cfg_.poolSize > 0 ? cfg_.poolSize : 8;
    for (int i = 0; i < n; ++i) {
        MYSQL* conn = createConnection(err);
        if (!conn) {
            while (!idle_.empty()) {
                mysql_close(idle_.front());
                idle_.pop();
            }
            return false;
        }
        idle_.push(conn);
    }
    return true;
}

void MysqlPool::close() {
    std::queue<MYSQL*> toClose;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stop_ && idle_.empty()) return;
        stop_ = true;
        toClose.swap(idle_);
    }
    cv_.notify_all();
    while (!toClose.empty()) {
        mysql_close(toClose.front());
        toClose.pop();
    }
}

MysqlPool::ConnGuard MysqlPool::acquire() {
    MYSQL* conn = nullptr;
    {
        std::unique_lock<std::mutex> lock(mtx_);
        cv_.wait(lock, [this] { return stop_ || !idle_.empty(); });
        if (stop_) return ConnGuard(this, nullptr);
        conn = idle_.front();
        idle_.pop();
    }
    // 借出期间做一次 ping；连接被服务端超时断开时自动重建。
    if (mysql_ping(conn) != 0) {
        mysql_close(conn);
        std::string err;
        conn = createConnection(err);
        if (!conn) {
            LOG_ERROR("mysql reconnect failed: " << err);
            return ConnGuard(this, nullptr);
        }
    }
    return ConnGuard(this, conn);
}

void MysqlPool::release(MYSQL* conn) {
    if (!conn) return;
    bool shouldClose = false;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (stop_) {
            shouldClose = true;
        } else {
            idle_.push(conn);
        }
    }
    if (shouldClose) {
        mysql_close(conn);
        return;
    }
    cv_.notify_one();
}

MysqlPool::ConnGuard::ConnGuard(MysqlPool* pool, MYSQL* conn) : pool_(pool), conn_(conn) {}

MysqlPool::ConnGuard::~ConnGuard() {
    if (pool_ && conn_) pool_->release(conn_);
}

MysqlPool::ConnGuard::ConnGuard(ConnGuard&& other) noexcept
    : pool_(other.pool_), conn_(other.conn_) {
    other.pool_ = nullptr;
    other.conn_ = nullptr;
}

MysqlPool::ConnGuard& MysqlPool::ConnGuard::operator=(ConnGuard&& other) noexcept {
    if (this != &other) {
        if (pool_ && conn_) pool_->release(conn_);
        pool_ = other.pool_;
        conn_ = other.conn_;
        other.pool_ = nullptr;
        other.conn_ = nullptr;
    }
    return *this;
}
