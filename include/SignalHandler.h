#pragma once
#include <csignal>

extern volatile sig_atomic_t g_stop;

// 安装 SIGINT/SIGTERM 处理器，并忽略 SIGPIPE。
void installSignalHandlers();
