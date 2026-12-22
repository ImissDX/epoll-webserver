#include "SignalHandler.h"
#include <cerrno>
#include <cstdio>

volatile sig_atomic_t g_stop = 0;

namespace {
void onStopSignal(int) {
    g_stop = 1;
}
}  // namespace

void installSignalHandlers() {
    struct sigaction sa{};
    sa.sa_handler = onStopSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;  // 不设 SA_RESTART，让阻塞调用被 EINTR 打断以便尽快退出
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    // 对端关闭后继续 write 会收到 SIGPIPE，默认行为是直接杀掉进程。
    struct sigaction ign{};
    ign.sa_handler = SIG_IGN;
    sigemptyset(&ign.sa_mask);
    sigaction(SIGPIPE, &ign, nullptr);
}
