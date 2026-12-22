#include "RedisClient.h"
#include "Logger.h"
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace {
bool setSocketTimeouts(int fd, int timeoutMs) {
    struct timeval tv{};
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0) return false;
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) != 0) return false;
    return true;
}
}  // namespace

RedisClient::RedisClient(std::string host, int port, std::string password, int timeoutMs)
    : host_(std::move(host)), port_(port), password_(std::move(password)),
      timeoutMs_(timeoutMs > 0 ? timeoutMs : 2000) {}

RedisClient::~RedisClient() {
    close();
}

bool RedisClient::ensureConnectedLocked(std::string& err) {
    if (fd_ >= 0) return true;

    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    std::string portStr = std::to_string(port_);
    int rc = getaddrinfo(host_.c_str(), portStr.c_str(), &hints, &res);
    if (rc != 0) {
        err = std::string("getaddrinfo failed: ") + gai_strerror(rc);
        return false;
    }

    int fd = -1;
    std::string lastErr = "no address";
    for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
        fd = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) {
            lastErr = "socket() failed";
            continue;
        }
        // 非阻塞 connect + poll 控制连接超时
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int cr = ::connect(fd, p->ai_addr, p->ai_addrlen);
        if (cr != 0 && errno != EINPROGRESS) {
            lastErr = std::string("connect failed: ") + std::strerror(errno);
            ::close(fd);
            fd = -1;
            continue;
        }
        if (cr != 0) {
            struct pollfd pfd{};
            pfd.fd = fd;
            pfd.events = POLLOUT;
            int pr = poll(&pfd, 1, timeoutMs_);
            if (pr <= 0) {
                lastErr = (pr == 0) ? "connect timeout" : std::string("poll failed");
                ::close(fd);
                fd = -1;
                continue;
            }
            int soErr = 0;
            socklen_t slen = sizeof(soErr);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &slen);
            if (soErr != 0) {
                lastErr = std::string("connect failed: ") + std::strerror(soErr);
                ::close(fd);
                fd = -1;
                continue;
            }
        }
        fcntl(fd, F_SETFL, flags);  // 恢复阻塞模式
        setSocketTimeouts(fd, timeoutMs_);
        break;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        err = "redis connect " + host_ + ":" + portStr + " failed: " + lastErr;
        return false;
    }
    fd_ = fd;
    inBuf_.clear();
    inPos_ = 0;

    if (!password_.empty()) {
        // 直接发送 AUTH，不经过 executeLocked，避免失败后递归重连
        std::string cmd = "*2\r\n$4\r\nAUTH\r\n$" + std::to_string(password_.size()) + "\r\n" +
                          password_ + "\r\n";
        Reply reply;
        if (!sendAllLocked(cmd) || !readReplyLocked(reply) || reply.type != '+') {
            err = "redis AUTH failed";
            closeLocked();
            return false;
        }
    }
    return true;
}

void RedisClient::closeLocked() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    inBuf_.clear();
    inPos_ = 0;
}

void RedisClient::close() {
    std::lock_guard<std::mutex> lock(mtx_);
    closeLocked();
}

void RedisClient::compactLocked() {
    if (inPos_ == inBuf_.size()) {
        inBuf_.clear();
        inPos_ = 0;
    } else if (inPos_ >= 4096) {
        inBuf_.erase(0, inPos_);
        inPos_ = 0;
    }
}

bool RedisClient::sendAllLocked(const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        ssize_t n = ::send(fd_, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool RedisClient::readLineLocked(std::string& line) {
    for (;;) {
        size_t pos = inBuf_.find("\r\n", inPos_);
        if (pos != std::string::npos) {
            line.assign(inBuf_, inPos_, pos - inPos_);
            inPos_ = pos + 2;
            compactLocked();
            return true;
        }
        if (inBuf_.size() - inPos_ > 64 * 1024) return false;  // 异常超长行
        char tmp[4096];
        ssize_t n = ::recv(fd_, tmp, sizeof(tmp), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        inBuf_.append(tmp, static_cast<size_t>(n));
    }
}

bool RedisClient::readExactLocked(std::string& out, size_t n) {
    while (inBuf_.size() - inPos_ < n) {
        char tmp[4096];
        ssize_t r = ::recv(fd_, tmp, sizeof(tmp), 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (r == 0) return false;
        inBuf_.append(tmp, static_cast<size_t>(r));
    }
    out.assign(inBuf_, inPos_, n);
    inPos_ += n;
    compactLocked();
    return true;
}

bool RedisClient::readReplyLocked(Reply& reply) {
    reply = Reply();
    std::string line;
    if (!readLineLocked(line) || line.empty()) return false;
    reply.type = line[0];
    std::string rest = line.substr(1);
    switch (reply.type) {
        case '+':
            reply.str = rest;
            return true;
        case '-':
            reply.str = rest;
            LOG_DEBUG("redis error reply: " << rest);
            return false;
        case ':':
            reply.str = rest;
            return true;
        case '$': {
            char* end = nullptr;
            long long len = std::strtoll(rest.c_str(), &end, 10);
            if (end == rest.c_str() || *end != '\0' || len < -1 || len > 16 * 1024 * 1024) {
                return false;
            }
            if (len == -1) {
                reply.isNil = true;
                return true;
            }
            if (!readExactLocked(reply.str, static_cast<size_t>(len))) return false;
            std::string crlf;
            if (!readExactLocked(crlf, 2) || crlf != "\r\n") return false;
            return true;
        }
        default:
            return false;  // 数组等类型本项目用不到
    }
}

bool RedisClient::executeLocked(const std::vector<std::string>& args, Reply& reply) {
    if (args.empty()) return false;
    std::string cmd = "*" + std::to_string(args.size()) + "\r\n";
    for (const auto& a : args) {
        cmd += "$" + std::to_string(a.size()) + "\r\n" + a + "\r\n";
    }
    if (fd_ >= 0 && !sendAllLocked(cmd)) {
        closeLocked();
    }
    if (fd_ < 0) {
        std::string err;
        if (!ensureConnectedLocked(err)) {
            LOG_ERROR(err);
            return false;
        }
        if (!sendAllLocked(cmd)) {
            closeLocked();
            return false;
        }
    }
    if (!readReplyLocked(reply)) {
        closeLocked();
        return false;
    }
    return true;
}

bool RedisClient::init(std::string& err) {
    std::lock_guard<std::mutex> lock(mtx_);
    return ensureConnectedLocked(err);
}

std::optional<std::string> RedisClient::get(const std::string& key) {
    std::lock_guard<std::mutex> lock(mtx_);
    Reply reply;
    if (!executeLocked({"GET", key}, reply)) return std::nullopt;
    if (reply.type != '$' || reply.isNil) return std::nullopt;
    return reply.str;
}

bool RedisClient::set(const std::string& key, const std::string& value, int ttlSec) {
    std::lock_guard<std::mutex> lock(mtx_);
    Reply reply;
    if (ttlSec > 0) {
        if (!executeLocked({"SET", key, value, "EX", std::to_string(ttlSec)}, reply)) return false;
    } else {
        if (!executeLocked({"SET", key, value}, reply)) return false;
    }
    return reply.type == '+' && reply.str == "OK";
}

bool RedisClient::del(const std::string& key) {
    std::lock_guard<std::mutex> lock(mtx_);
    Reply reply;
    if (!executeLocked({"DEL", key}, reply)) return false;
    return reply.type == ':' && reply.str != "0";
}

bool RedisClient::expire(const std::string& key, int ttlSec) {
    std::lock_guard<std::mutex> lock(mtx_);
    Reply reply;
    if (!executeLocked({"EXPIRE", key, std::to_string(ttlSec)}, reply)) return false;
    return reply.type == ':' && reply.str == "1";
}
