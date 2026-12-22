#include "Logger.h"
#include <chrono>
#include <cstdio>
#include <ctime>
#include <mutex>

namespace {
std::mutex g_logMutex;
Logger::Level g_level = Logger::INFO;

const char* levelName(Logger::Level l) {
    switch (l) {
        case Logger::DEBUG: return "DEBUG";
        case Logger::INFO: return "INFO";
        case Logger::WARN: return "WARN";
        case Logger::ERROR: return "ERROR";
    }
    return "INFO";
}
}  // namespace

void Logger::setLevel(Level level) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_level = level;
}

void Logger::log(Level level, const char* file, int line, const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (level < g_level) return;

    using namespace std::chrono;
    auto now = system_clock::now();
    time_t t = system_clock::to_time_t(now);
    int ms = static_cast<int>(duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000);
    std::tm tmv{};
#if defined(_WIN32)
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif

    // 取 basename，输出简短些
    const char* base = file;
    for (const char* p = file; *p; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }

    char buf[256];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%03d [%s] %s:%d ",
                  tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min,
                  tmv.tm_sec, ms, levelName(level), base, line);
    // 写 stderr，避免和 stdout 的业务输出混在一起；stdio 自带锁，日志本身不会再穿插
    std::fputs(buf, stderr);
    std::fputs(msg.c_str(), stderr);
    std::fputc('\n', stderr);
    std::fflush(stderr);
}
