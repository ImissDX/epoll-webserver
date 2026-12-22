#pragma once
#include <sstream>
#include <string>

class Logger {
public:
    enum Level { DEBUG = 0, INFO = 1, WARN = 2, ERROR = 3 };
    static void setLevel(Level level);
    static void log(Level level, const char* file, int line, const std::string& msg);
};

#define LOG_DEBUG(msg)                                                       \
    do {                                                                     \
        std::ostringstream _oss;                                             \
        _oss << msg;                                                         \
        Logger::log(Logger::DEBUG, __FILE__, __LINE__, _oss.str());          \
    } while (0)

#define LOG_INFO(msg)                                                        \
    do {                                                                     \
        std::ostringstream _oss;                                             \
        _oss << msg;                                                         \
        Logger::log(Logger::INFO, __FILE__, __LINE__, _oss.str());           \
    } while (0)

#define LOG_WARN(msg)                                                        \
    do {                                                                     \
        std::ostringstream _oss;                                             \
        _oss << msg;                                                         \
        Logger::log(Logger::WARN, __FILE__, __LINE__, _oss.str());           \
    } while (0)

#define LOG_ERROR(msg)                                                       \
    do {                                                                     \
        std::ostringstream _oss;                                             \
        _oss << msg;                                                         \
        Logger::log(Logger::ERROR, __FILE__, __LINE__, _oss.str());          \
    } while (0)
