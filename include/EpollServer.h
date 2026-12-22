#pragma once
#include "Config.h"
#include "Connection.h"
#include "HttpMessage.h"
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

class ThreadPool;
class TimerManager;
class HttpService;

// 单线程 Reactor：epoll 事件循环负责 accept、读写、HTTP 解析；
// 线程池负责路由与业务（MySQL/Redis/静态文件读取），完成后通过 eventfd 回传。
class EpollServer {
public:
    EpollServer(const Config& cfg, ThreadPool& pool, TimerManager& timer, HttpService& service);
    ~EpollServer();

    EpollServer(const EpollServer&) = delete;
    EpollServer& operator=(const EpollServer&) = delete;

    bool init(std::string& err);
    void run();

    // 任意线程可调用：请求事件循环关闭某条连接（超时定时器会调用）。
    void postClose(uint64_t connId);

private:
    struct PendingRequest {
        uint64_t connId = 0;
        std::shared_ptr<HttpRequest> req;
        std::string peer;
        size_t consumed = 0;
        bool keepAlive = true;
    };

    struct Action {
        enum class Type { Response, Close };
        Type type = Type::Close;
        uint64_t connId = 0;
        std::string response;
        size_t consumed = 0;
        bool closeAfter = false;
    };

    void acceptAll();
    void addConnection(int fd, const std::string& peer);
    void closeConnection(uint64_t connId);
    void refreshTimer(const std::shared_ptr<Connection>& conn);
    uint32_t desiredEvents(const std::shared_ptr<Connection>& conn) const;
    void updateEvents(const std::shared_ptr<Connection>& conn);
    bool flushWrite(const std::shared_ptr<Connection>& conn);
    void afterWriteDrained(const std::shared_ptr<Connection>& conn);
    void handleReadable(const std::shared_ptr<Connection>& conn);
    void tryHandleRequest(const std::shared_ptr<Connection>& conn);
    void queueErrorAndClose(const std::shared_ptr<Connection>& conn, int status,
                            const std::string& msg);
    bool submitTask(const std::shared_ptr<Connection>& conn, const PendingRequest& pr);
    void drainPending();
    void handleWake();
    void processActions();
    void postAction(Action&& action);

    int port_ = 8080;
    int maxConnections_ = 4096;
    int connTimeoutSec_ = 60;
    size_t maxHeaderBytes_ = 8192;
    size_t maxBodyBytes_ = 1024 * 1024;
    int64_t timeoutMs_ = 60000;

    int epfd_ = -1;
    int listenFd_ = -1;
    int wakeFd_ = -1;

    ThreadPool& pool_;
    TimerManager& timer_;
    HttpService& service_;

    std::unordered_map<uint64_t, std::shared_ptr<Connection>> conns_;
    uint64_t nextConnId_ = 3;

    std::deque<PendingRequest> pending_;

    std::mutex actionMutex_;
    std::deque<Action> actions_;
};
