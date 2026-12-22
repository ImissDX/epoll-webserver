cmake_minimum_required(VERSION 3.16)
project(epoll_webserver CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)  # 需要 accept4 / epoll / eventfd 等 GNU 扩展

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_compile_options(-Wall -Wextra -Wpedantic)
add_compile_definitions(_GNU_SOURCE)

find_package(Threads REQUIRED)

# MySQL C 客户端库：Ubuntu/Debian 装 libmysqlclient-dev（或 default-libmysqlclient-dev）
find_path(MYSQL_INCLUDE_DIR NAMES mysql.h PATH_SUFFIXES mysql mariadb)
find_library(MYSQL_LIBRARY NAMES mysqlclient mariadb mysql)
if(NOT MYSQL_INCLUDE_DIR OR NOT MYSQL_LIBRARY)
    message(FATAL_ERROR
        "未找到 MySQL 客户端开发库。Ubuntu/Debian 请先执行：\n"
        "  sudo apt install -y libmysqlclient-dev\n"
        "或：sudo apt install -y libmariadb-dev")
endif()
message(STATUS "MySQL include: ${MYSQL_INCLUDE_DIR}")
message(STATUS "MySQL library: ${MYSQL_LIBRARY}")

add_executable(webserver
    src/main.cpp
    src/Config.cpp
    src/Logger.cpp
    src/ThreadPool.cpp
    src/TimerManager.cpp
    src/SignalHandler.cpp
    src/HttpMessage.cpp
    src/HttpParser.cpp
    src/MysqlPool.cpp
    src/RedisClient.cpp
    src/SessionManager.cpp
    src/UserService.cpp
    src/HttpService.cpp
    src/EpollServer.cpp
)
target_include_directories(webserver PRIVATE include ${MYSQL_INCLUDE_DIR})
target_link_libraries(webserver PRIVATE Threads::Threads ${MYSQL_LIBRARY})

# 纯逻辑单元测试（不依赖 MySQL/Redis/epoll），Linux 和 Windows 都能编译
add_executable(unit_tests
    tests/unit_tests.cpp
    src/Config.cpp
    src/Logger.cpp
    src/ThreadPool.cpp
    src/TimerManager.cpp
    src/HttpMessage.cpp
    src/HttpParser.cpp
)
target_include_directories(unit_tests PRIVATE include)
target_link_libraries(unit_tests PRIVATE Threads::Threads)

enable_testing()
add_test(NAME unit_tests COMMAND unit_tests)
