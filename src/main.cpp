#include "Config.h"
#include "EpollServer.h"
#include "HttpService.h"
#include "Logger.h"
#include "MysqlPool.h"
#include "RedisClient.h"
#include "SessionManager.h"
#include "SignalHandler.h"
#include "ThreadPool.h"
#include "TimerManager.h"
#include "UserService.h"
#include <cctype>
#include <cstdio>
#include <exception>
#include <string>

namespace {

Logger::Level parseLogLevel(const std::string& s) {
    std::string v = s;
    for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (v == "debug") return Logger::DEBUG;
    if (v == "warn" || v == "warning") return Logger::WARN;
    if (v == "error") return Logger::ERROR;
    return Logger::INFO;
}

int runServer(const std::string& configPath) {
    std::string err;

    Config cfg;
    if (!cfg.load(configPath, err)) {
        std::fprintf(stderr, "Config error: %s\n", err.c_str());
        return 1;
    }
    Logger::setLevel(parseLogLevel(cfg.getString("log.level", "info")));
    installSignalHandlers();

    // ---------- MySQL ----------
    MysqlPool::Config mc;
    mc.host = cfg.getString("mysql.host", "127.0.0.1");
    mc.port = cfg.getInt("mysql.port", 3306);
    mc.user = cfg.getString("mysql.user", "webapp");
    mc.password = cfg.getString("mysql.password", "");
    mc.database = cfg.getString("mysql.database", "webapp");
    mc.poolSize = cfg.getInt("mysql.pool_size", 8);
    MysqlPool mysqlPool(mc);
    if (!mysqlPool.init(err)) {
        std::fprintf(stderr, "MySQL pool init failed: %s\n", err.c_str());
        return 1;
    }
    LOG_INFO("MySQL pool ready, size=" << mc.poolSize);

    // ---------- Redis ----------
    RedisClient redis(cfg.getString("redis.host", "127.0.0.1"),
                      cfg.getInt("redis.port", 6379),
                      cfg.getString("redis.password", ""),
                      cfg.getInt("redis.timeout_ms", 2000));
    if (!redis.init(err)) {
        std::fprintf(stderr, "Redis init failed: %s\n", err.c_str());
        return 1;
    }
    LOG_INFO("Redis connected");

    const int sessionTtl = cfg.getInt("session.ttl_sec", 86400);
    SessionManager sessions(&redis, sessionTtl);
    UserService users(&mysqlPool);
    const std::string webRoot = cfg.getString("server.webroot", "./webroot");
    HttpService service(webRoot, &users, &sessions, &redis, sessionTtl);

    // ---------- 线程池 / 定时器 / 服务器 ----------
    const int threadNum = cfg.getInt("server.thread_num", 4);
    const int queueSize = cfg.getInt("server.task_queue_size", 1024);
    ThreadPool threadPool(static_cast<size_t>(threadNum), static_cast<size_t>(queueSize),
                          [] { mysql_thread_init(); }, [] { mysql_thread_end(); });
    TimerManager timer(nullptr, 1000);
    EpollServer server(cfg, threadPool, timer, service);
    if (!server.init(err)) {
        std::fprintf(stderr, "Server init failed: %s\n", err.c_str());
        return 1;
    }
    timer.start();
    LOG_INFO("thread pool: " << threadNum << " threads, queue " << queueSize
                             << ", webroot=" << webRoot);
    server.run();

    // 先停定时器，再等业务线程退出；此时 server（eventfd/epoll）仍存活
    timer.stop();
    threadPool.stop();
    LOG_INFO("server stopped cleanly");
    return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
    const std::string configPath = (argc > 1) ? argv[1] : "config.ini";
    if (!MysqlPool::globalInit()) {
        std::fprintf(stderr, "mysql_library_init failed\n");
        return 1;
    }
    int rc = 1;
    try {
        rc = runServer(configPath);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Fatal exception: %s\n", e.what());
        rc = 1;
    } catch (...) {
        std::fprintf(stderr, "Fatal unknown exception\n");
        rc = 1;
    }
    MysqlPool::globalEnd();
    return rc;
}
