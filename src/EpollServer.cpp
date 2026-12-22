#include "EpollServer.h"
#include "HttpParser.h"
#include "HttpService.h"
#include "Logger.h"
#include "SignalHandler.h"
#include "ThreadPool.h"
#include "TimerManager.h"
#include "Util.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {
constexpr uint64_t kListenId = 1;
constexpr uint64_t kWakeId = 2;

std::string peerToString(const sockaddr_storage& addr, socklen_t len) {
    char host[NI_MAXHOST];
    char serv[NI_MAXSERV];
    if (getnameinfo(reinterpret_cast<const sockaddr*>(&addr), len, host, sizeof(host), serv,
                    sizeof(serv), NI_NUMERICHOST | NI_NUMERICSERV) == 0) {
        return std::string(host) + ":" + serv;
    }
    return "unknown";
}
}  // namespace

EpollServer::EpollServer(const Config& cfg, ThreadPool& pool, TimerManager& timer,
                         HttpService& service)
    : pool_(pool), timer_(timer), service_(service) {
    port_ = cfg.getInt("server.port", 8080);
    maxConnections_ = std::max(1, cfg.getInt("server.max_connections", 4096));
    connTimeoutSec_ = std::max(1, cfg.getInt("server.conn_timeout_sec", 60));
    timeoutMs_ = static_cast<int64_t>(connTimeoutSec_) * 1000;
    maxHeaderBytes_ =
        static_cast<size_t>(std::max(1024, cfg.getInt("server.max_header_bytes", 8192)));
    maxBodyBytes_ =
        static_cast<size_t>(std::max(0, cfg.getInt("server.max_body_bytes", 1024 * 1024)));
}

EpollServer::~EpollServer() {
    for (auto& kv : conns_) {
        if (kv.second) kv.second->closeFd();
    }
    conns_.clear();
    if (listenFd_ >= 0) ::close(listenFd_);
    if (wakeFd_ >= 0) ::close(wakeFd_);
    if (epfd_ >= 0) ::close(epfd_);
}

bool EpollServer::init(std::string& err) {
    epfd_ = epoll_create1(EPOLL_CLOEXEC);
    if (epfd_ < 0) {
        err = std::string("epoll_create1 failed: ") + std::strerror(errno);
        return false;
    }

    listenFd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (listenFd_ < 0) {
        err = std::string("socket failed: ") + std::strerror(errno);
        return false;
    }
    int opt = 1;
    setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(port_));
    if (::bind(listenFd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        err = std::string("bind port ") + std::to_string(port_) + " failed: " + std::strerror(errno);
        return false;
    }
    if (::listen(listenFd_, SOMAXCONN) < 0) {
        err = std::string("listen failed: ") + std::strerror(errno);
        return false;
    }

    wakeFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wakeFd_ < 0) {
        err = std::string("eventfd failed: ") + std::strerror(errno);
        return false;
    }

    epoll_event ev{};
    ev.events = EPOLLIN;  // 监听套接字用水平触发即可
    ev.data.u64 = kListenId;
    if (epoll_ctl(epfd_, EPOLL_CTL_ADD, listenFd_, &ev) < 0) {
        err = std::string("epoll_ctl add listen failed: ") + std::strerror(errno);
        return false;
    }
    ev.data.u64 = kWakeId;
    if (epoll_ctl(epfd_, EPOLL_CTL_ADD, wakeFd_, &ev) < 0) {
        err = std::string("epoll_ctl add wake failed: ") + std::strerror(errno);
        return false;
    }

    timer_.setCallback([this](uint64_t connId) { postClose(connId); });
    return true;
}

void EpollServer::run() {
    LOG_INFO("server listening on 0.0.0.0:" << port_);
    constexpr int kMaxEvents = 128;
    epoll_event events[kMaxEvents];

    while (!g_stop) {
        int n = epoll_wait(epfd_, events, kMaxEvents, 1000);
        if (n < 0) {
            if (errno == EINTR) continue;
            LOG_ERROR("epoll_wait failed: " << std::strerror(errno));
            break;
        }
        for (int i = 0; i < n; ++i) {
            const uint64_t id = events[i].data.u64;
            const uint32_t ev = events[i].events;
            if (id == kListenId) {
                acceptAll();
                continue;
            }
            if (id == kWakeId) {
                handleWake();
                continue;
            }
            auto it = conns_.find(id);
            if (it == conns_.end()) continue;
            std::shared_ptr<Connection> conn = it->second;
            if (conn->fd < 0) continue;

            if (ev & EPOLLERR) {
                closeConnection(id);
                continue;
            }
            if (ev & EPOLLOUT) {
                if (!flushWrite(conn)) {
                    closeConnection(id);
                    continue;
                }
                if (conn->fd < 0) continue;
                if (conn->writeOffset >= conn->writeBuf.size()) {
                    afterWriteDrained(conn);
                } else if (conn->fd >= 0) {
                    updateEvents(conn);
                }
                continue;
            }
            if (ev & (EPOLLIN | EPOLLRDHUP | EPOLLHUP)) {
                handleReadable(conn);
            }
        }
        drainPending();
        processActions();
    }
    LOG_INFO("event loop exited");
}

void EpollServer::acceptAll() {
    for (;;) {
        sockaddr_storage addr{};
        socklen_t addrLen = sizeof(addr);
        int fd = ::accept4(listenFd_, reinterpret_cast<sockaddr*>(&addr), &addrLen,
                           SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            LOG_ERROR("accept4 failed: " << std::strerror(errno));
            break;
        }
        if (static_cast<int>(conns_.size()) >= maxConnections_) {
            ::close(fd);
            static thread_local uint64_t rejected = 0;
            if (++rejected % 100 == 1) {
                LOG_WARN("max connections reached (" << maxConnections_
                                                     << "), rejected " << rejected << " so far");
            }
            continue;
        }
        addConnection(fd, peerToString(addr, addrLen));
    }
}

void EpollServer::addConnection(int fd, const std::string& peer) {
    auto conn = std::make_shared<Connection>();
    conn->id = nextConnId_++;
    conn->fd = fd;
    conn->peer = peer;
    conn->wantRead = true;
    conn->lastActiveMs = util::steadyNowMs();
    conn->events = EPOLLIN | EPOLLET | EPOLLRDHUP;

    epoll_event ev{};
    ev.events = conn->events;
    ev.data.u64 = conn->id;
    if (epoll_ctl(epfd_, EPOLL_CTL_ADD, fd, &ev) < 0) {
        LOG_ERROR("epoll_ctl add conn failed: " << std::strerror(errno));
        ::close(fd);
        return;
    }
    const uint64_t id = conn->id;
    conns_[id] = conn;
    timer_.addOrRefresh(id, connTimeoutSec_);
    LOG_DEBUG("accepted conn=" << id << " peer=" << peer);
}

void EpollServer::closeConnection(uint64_t connId) {
    auto it = conns_.find(connId);
    if (it == conns_.end()) return;
    std::shared_ptr<Connection> conn = it->second;
    if (conn->fd >= 0) {
        epoll_ctl(epfd_, EPOLL_CTL_DEL, conn->fd, nullptr);
        conn->closeFd();
    }
    timer_.cancel(connId);
    conns_.erase(it);
    LOG_DEBUG("closed conn=" << connId);
}

void EpollServer::refreshTimer(const std::shared_ptr<Connection>& conn) {
    conn->lastActiveMs = util::steadyNowMs();
    timer_.addOrRefresh(conn->id, connTimeoutSec_);
}

uint32_t EpollServer::desiredEvents(const std::shared_ptr<Connection>& conn) const {
    uint32_t ev = 0;
    // busy 或还有待写数据时暂停读；写完后在 afterWriteDrained 中恢复。
    if (!conn->busy && conn->wantRead && conn->writeOffset >= conn->writeBuf.size()) {
        ev |= EPOLLIN;
    }
    if (conn->writeOffset < conn->writeBuf.size()) {
        ev |= EPOLLOUT;
    }
    return ev;
}

void EpollServer::updateEvents(const std::shared_ptr<Connection>& conn) {
    if (conn->fd < 0) return;
    const uint32_t want = desiredEvents(conn) | EPOLLET | EPOLLRDHUP;
    if (want == conn->events) return;
    epoll_event ev{};
    ev.events = want;
    ev.data.u64 = conn->id;
    if (epoll_ctl(epfd_, EPOLL_CTL_MOD, conn->fd, &ev) < 0) {
        LOG_ERROR("epoll_ctl mod conn=" << conn->id << " failed: " << std::strerror(errno));
        closeConnection(conn->id);
        return;
    }
    conn->events = want;
}

bool EpollServer::flushWrite(const std::shared_ptr<Connection>& conn) {
    if (conn->fd < 0) return false;
    bool wrote = false;
    while (conn->writeOffset < conn->writeBuf.size()) {
        ssize_t n = ::send(conn->fd, conn->writeBuf.data() + conn->writeOffset,
                           conn->writeBuf.size() - conn->writeOffset, MSG_NOSIGNAL);
        if (n > 0) {
            conn->writeOffset += static_cast<size_t>(n);
            wrote = true;
        } else if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            return false;
        } else {
            return false;
        }
    }
    if (wrote) refreshTimer(conn);
    if (conn->writeOffset >= conn->writeBuf.size()) {
        conn->writeBuf.clear();
        conn->writeOffset = 0;
    }
    return true;
}

void EpollServer::afterWriteDrained(const std::shared_ptr<Connection>& conn) {
    if (conn->fd < 0) return;
    if (conn->closeAfterWrite || conn->peerClosed) {
        closeConnection(conn->id);
        return;
    }
    conn->wantRead = true;
    conn->busy = false;

    // 先尝试处理 readBuf 里已收完的流水线请求
    tryHandleRequest(conn);
    if (conn->fd < 0) return;

    // ET 模式下，连接 busy 期间可能有数据积压在 socket 接收缓冲区：
    // 这里主动读一次直到 EAGAIN，避免丢失“边沿”。
    if (!conn->busy && conn->writeOffset >= conn->writeBuf.size()) {
        handleReadable(conn);
        if (conn->fd < 0) return;
    }
    if (conn->fd >= 0) updateEvents(conn);
}

void EpollServer::handleReadable(const std::shared_ptr<Connection>& conn) {
    if (conn->fd < 0) return;
    // busy（等待业务线程）或正在写响应时不应读，直接忽略残留事件
    if (conn->busy || conn->writeOffset < conn->writeBuf.size()) return;

    bool eof = false;
    bool fatal = false;
    bool gotData = false;
    char buf[16384];

    for (;;) {
        ssize_t n = ::recv(conn->fd, buf, sizeof(buf), 0);
        if (n > 0) {
            gotData = true;
            if (conn->readBuf.size() + static_cast<size_t>(n) >
                maxHeaderBytes_ + maxBodyBytes_ + 16) {
                queueErrorAndClose(conn, 413, "413 Payload Too Large");
                return;
            }
            conn->readBuf.append(buf, static_cast<size_t>(n));
            continue;
        }
        if (n == 0) {
            eof = true;  // 对端关闭写端（半关闭）
            break;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        if (errno == ECONNRESET) {
            eof = true;
            break;
        }
        fatal = true;
        break;
    }

    if (gotData) refreshTimer(conn);
    if (fatal) {
        closeConnection(conn->id);
        return;
    }
    if (eof) {
        conn->peerClosed = true;
        conn->wantRead = false;
    } else if (conn->readBuf.find("\r\n\r\n") == std::string::npos &&
               conn->readBuf.size() > maxHeaderBytes_) {
        queueErrorAndClose(conn, 431, "431 Request Header Fields Too Large");
        return;
    }

    tryHandleRequest(conn);
    if (conn->fd < 0) return;

    if (!conn->busy && conn->writeOffset >= conn->writeBuf.size()) {
        if (conn->closeAfterWrite || conn->peerClosed) {
            closeConnection(conn->id);
            return;
        }
    }
    updateEvents(conn);
}

void EpollServer::tryHandleRequest(const std::shared_ptr<Connection>& conn) {
    if (conn->fd < 0 || conn->busy) return;
    if (conn->writeOffset < conn->writeBuf.size()) return;
    if (conn->readBuf.empty()) {
        if (conn->closeAfterWrite || conn->peerClosed) closeConnection(conn->id);
        return;
    }

    HttpRequest req;
    ParseOutcome out = HttpParser::parse(conn->readBuf.data(), conn->readBuf.size(), req,
                                         maxHeaderBytes_, maxBodyBytes_);
    if (out.result == ParseResult::Incomplete) {
        if (conn->peerClosed) closeConnection(conn->id);
        return;
    }
    if (out.result == ParseResult::Error) {
        int status = out.status > 0 ? out.status : 400;
        queueErrorAndClose(conn, status,
                           std::to_string(status) + " " + util::statusReason(status));
        return;
    }

    PendingRequest pr;
    pr.connId = conn->id;
    pr.req = std::make_shared<HttpRequest>(std::move(req));
    pr.peer = conn->peer;
    pr.consumed = out.consumed;
    pr.keepAlive = pr.req->isKeepAlive();

    // 只取走当前请求，readBuf 里剩下的属于后续流水线请求
    conn->readBuf.erase(0, out.consumed);
    conn->busy = true;
    conn->wantRead = false;
    conn->closeAfterWrite = !pr.keepAlive || conn->peerClosed;

    if (!submitTask(conn, pr)) {
        // 线程池队列满：先把请求暂存在本连接上（连接 busy，不再读新数据），
        // 每轮事件循环 drainPending() 重试提交。
        pending_.push_back(std::move(pr));
        LOG_DEBUG("thread pool full, deferring conn=" << conn->id);
    }
    updateEvents(conn);
}

bool EpollServer::submitTask(const std::shared_ptr<Connection>& /*conn*/,
                             const PendingRequest& pr) {
    auto task = [this, pr]() {
        HttpResponse resp;
        try {
            resp = service_.handle(*pr.req, pr.peer);
        } catch (const std::exception& e) {
            LOG_ERROR("request handler exception: " << e.what());
            resp = HttpResponse::text(500, "500 Internal Server Error");
        } catch (...) {
            LOG_ERROR("request handler unknown exception");
            resp = HttpResponse::text(500, "500 Internal Server Error");
        }
        Action act;
        act.type = Action::Type::Response;
        act.connId = pr.connId;
        act.response = resp.serialize(pr.keepAlive);
        act.consumed = pr.consumed;
        act.closeAfter = !pr.keepAlive;
        postAction(std::move(act));
    };
    return pool_.submit(std::move(task));
}

void EpollServer::queueErrorAndClose(const std::shared_ptr<Connection>& conn, int status,
                                     const std::string& msg) {
    if (conn->fd < 0) return;
    HttpResponse r = HttpResponse::text(status, msg);
    conn->writeBuf = r.serialize(false);
    conn->writeOffset = 0;
    conn->closeAfterWrite = true;
    conn->wantRead = false;
    conn->busy = false;
    if (!flushWrite(conn)) {
        closeConnection(conn->id);
        return;
    }
    if (conn->writeOffset >= conn->writeBuf.size()) {
        closeConnection(conn->id);
        return;
    }
    updateEvents(conn);
}

void EpollServer::drainPending() {
    while (!pending_.empty()) {
        auto it = conns_.find(pending_.front().connId);
        if (it == conns_.end()) {
            pending_.pop_front();  // 连接已关闭，丢弃
            continue;
        }
        if (!submitTask(it->second, pending_.front())) break;  // 队列还是满的
        pending_.pop_front();
    }
}

void EpollServer::handleWake() {
    for (;;) {
        uint64_t value = 0;
        ssize_t n = ::read(wakeFd_, &value, sizeof(value));
        if (n < 0) {
            if (errno == EINTR) continue;
            break;  // EAGAIN 或出错
        }
        if (n != static_cast<ssize_t>(sizeof(value))) break;
    }
}

void EpollServer::postAction(Action&& action) {
    {
        std::lock_guard<std::mutex> lock(actionMutex_);
        actions_.push_back(std::move(action));
    }
    if (wakeFd_ < 0) return;
    uint64_t one = 1;
    for (;;) {
        ssize_t n = ::write(wakeFd_, &one, sizeof(one));
        if (n >= 0) break;
        if (errno == EINTR) continue;
        break;  // EAGAIN 时事件计数已可读，无需再写
    }
}

void EpollServer::processActions() {
    std::deque<Action> local;
    {
        std::lock_guard<std::mutex> lock(actionMutex_);
        local.swap(actions_);
    }
    for (auto& act : local) {
        auto it = conns_.find(act.connId);
        if (it == conns_.end()) continue;  // 连接早已关闭，丢弃过期结果
        std::shared_ptr<Connection> conn = it->second;

        if (act.type == Action::Type::Close) {
            // 定时线程可能发来旧的超时通知：只有确实超过 timeout 才关闭
            if (util::steadyNowMs() - conn->lastActiveMs >= timeoutMs_) {
                closeConnection(act.connId);
            }
            continue;
        }
        if (conn->fd < 0 || !conn->busy) continue;
        if (conn->writeOffset < conn->writeBuf.size()) continue;  // 不应发生

        conn->busy = false;
        conn->writeBuf.append(act.response);
        if (act.closeAfter) conn->closeAfterWrite = true;

        if (!flushWrite(conn)) {
            closeConnection(act.connId);
            continue;
        }
        if (conn->fd < 0) continue;
        if (conn->writeOffset >= conn->writeBuf.size()) {
            afterWriteDrained(conn);
        } else {
            conn->wantRead = false;
            updateEvents(conn);
        }
    }
}

void EpollServer::postClose(uint64_t connId) {
    Action act;
    act.type = Action::Type::Close;
    act.connId = connId;
    postAction(std::move(act));
}
