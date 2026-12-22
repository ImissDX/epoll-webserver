#pragma once
#include <cstdint>
#include <string>
#include <unistd.h>

// 一条客户端连接。只允许事件循环线程访问它的字段；
// 工作线程只处理 HttpRequest 并回传 (connId, response)。
struct Connection {
    uint64_t id = 0;
    int fd = -1;
    std::string peer;

    std::string readBuf;
    std::string writeBuf;
    size_t writeOffset = 0;

    bool wantRead = true;         // 是否在 epoll 中注册 EPOLLIN
    bool busy = false;            // 请求已派发/等待派发，尚未回写响应
    bool closeAfterWrite = false; // 响应写完后关闭
    bool peerClosed = false;      // 收到对端 FIN
    uint32_t events = 0;          // 当前在 epoll 中注册的事件掩码
    int64_t lastActiveMs = 0;     // 最近一次读写活动（steady clock 毫秒）

    Connection() = default;
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    void closeFd() {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
    ~Connection() { closeFd(); }
};
