# 高并发 Web 服务器（epoll + 线程池 + MySQL + Redis）

这是一个面向 C++ 后端实习面试的完整小项目：单线程 Reactor（epoll 边缘触发）+ 固定线程池处理业务 + 最小堆定时器管理连接超时 + MySQL 连接池 + 手写 RESP 的 Redis 客户端，支持 HTTP/1.1 静态资源、用户注册/登录/登出、个人资料查询（Redis 缓存）以及一个简单的网页前端。

> 说明：本项目目标是在 Linux 下运行。Windows 只能编译/运行纯逻辑单元测试（HTTP 解析、配置、线程池、定时器等），epoll、eventfd 等是 Linux 专有接口。

## 功能特性

- HTTP/1.1：支持 GET/POST、`Content-Length` 请求体、查询参数、表单参数、Cookie、keep-alive 长连接
- 请求解析状态机：处理粘包/半包，限制请求行、请求头、请求体大小
- epoll 边缘触发 + 非阻塞 IO，支持 accept 限流与连接超时关闭
- 固定大小线程池 + 有界任务队列；队列满时暂存请求并限制新连接，形成背压
- 定时器线程：最小堆管理连接超时，惰性删除减少堆内删除开销
- MySQL 连接池：互斥锁 + 条件变量 + RAII 连接守卫，支持 ping 与断线重连
- Redis：手写 RESP 协议客户端；会话存储、登录态校验、个人资料 60 秒缓存
- 输入校验、SQL 转义、静态文件路径穿越防护、HttpOnly/SameSite Cookie
- 线程安全日志（stderr），Ctrl+C 优雅退出
- 网页前端（登录/注册/个人资料/健康检查）与 API 测试脚本、wrk 压测脚本

## 技术栈

C++17 / Linux / epoll / 线程池 / 定时器 / MySQL 5.7+/8.0 / Redis 5+ / CMake / GitHub 风格的 Makefile 构建链

## 目录结构

```text
epoll-webserver/
├── CMakeLists.txt
├── config.ini                 # 配置文件（分节，如 server.port）
├── include/                   # 15 个头文件
│   ├── Config.h  Logger.h  Util.h
│   ├── ThreadPool.h  TimerManager.h  SignalHandler.h
│   ├── HttpMessage.h  HttpParser.h
│   ├── MysqlPool.h  RedisClient.h  SessionManager.h  UserService.h
│   ├── HttpService.h  Connection.h  EpollServer.h
├── src/                       # 对应实现 + main.cpp
├── sql/init.sql               # 建库、建表、建账号
├── webroot/                   # 前端页面与静态资源
│   ├── index.html  static/app.js  static/style.css
├── scripts/
│   ├── setup_ubuntu.sh        # Ubuntu 依赖与 MySQL/Redis 安装
│   ├── build.sh               # CMake 构建
│   ├── test_api.sh            # curl 接口回归测试
│   └── wrk_bench.sh           # wrk 压测脚本
├── tests/unit_tests.cpp       # 纯逻辑单元测试（Linux 用 cmake --build build --target unit_tests）
└── docs/
    ├── 01-配置与部署.md
    ├── 02-常见坑与排错.md
    └── 03-项目知识点讲解.md
```

## 快速开始（Ubuntu 22.04/24.04 或 WSL2 的 Ubuntu）

### 1. 安装依赖

```bash
cd /你的路径/epoll-webserver
sudo bash scripts/setup_ubuntu.sh
```

脚本会安装 `build-essential cmake libmysqlclient-dev mysql-server redis-server curl wrk` 并启动 MySQL、Redis。也可以手动安装：

```bash
sudo apt update
sudo apt install -y build-essential cmake libmysqlclient-dev mysql-server redis-server curl
# wrk 可选，用于压测
sudo apt install -y wrk || echo "wrk 源里没有的话，按 docs/02 的说明从源码编译"
```

### 2. 初始化数据库

```bash
sudo mysql < sql/init.sql
```

`sql/init.sql` 会创建数据库 `webapp`、表 `users`、账号 `webapp`（密码 `webapp_pass`，只允许本机 127.0.0.1/localhost 连接，只有增删改查权限）。

验证：

```bash
mysql -h 127.0.0.1 -u webapp -pwebapp_pass -e "USE webapp; SHOW TABLES;"
```

### 3. 编译

```bash
bash scripts/build.sh
```

等价于：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

产物是 `./build/webserver`。

### 4. 启动

**必须在项目根目录启动**（`config.ini` 里 `webroot=./webroot` 是相对路径）：

```bash
./build/webserver config.ini
```

启动成功会看到类似日志：`mysql pool initialized: 8 connections`、`redis connected: 127.0.0.1:6379`、`server listening on 0.0.0.0:8080`。若 8080 被占用，修改 `config.ini` 的 `server.port`。

### 5. 验证

```bash
curl http://127.0.0.1:8080/api/health
# {"code":0,"data":{"status":"ok"}}

curl http://127.0.0.1:8080/
# 返回前端页面 HTML

bash scripts/test_api.sh
# 脚本会依次测试 health、注册、登录、个人资料（两次，验证 Redis 缓存）、登出、登出后 401
```

浏览器打开 `http://127.0.0.1:8080/` 可以看到登录/注册页面。

### 6. 压测（可选）

```bash
bash scripts/wrk_bench.sh
```

默认压测 `GET /static/app.js`：4 线程、1000 并发连接、30 秒、输出延迟分布。**简历上的 QPS/P99 必须是你自己机器上的真实数据**，不要照抄任何示例数字。

## 配置项（config.ini）

```ini
[server]
port=8080
max_connections=4096
conn_timeout_sec=60
thread_num=4
task_queue_size=1024
max_header_bytes=8192
max_body_bytes=1048576
webroot=./webroot

[mysql]
host=127.0.0.1
port=3306
user=webapp
password=webapp_pass
database=webapp
pool_size=8

[redis]
host=127.0.0.1
port=6379
password=
timeout_ms=2000

[session]
ttl_sec=86400

[log]
level=info
```

- 配置解析支持 `[section]`，程序内读键名是 `section.key`（例如 `server.port`）。
- 值不要写行内注释；不要加多余的引号。
- `webroot` 可以改成绝对路径，例如 `/opt/epoll-webserver/webroot`。

## API 一览

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| GET | `/api/health` | 健康检查，返回 `{"code":0,"data":{"status":"ok"}}` |
| POST | `/api/register` | 表单 `username`、`password`，成功 201，重复用户名 409 |
| POST | `/api/login` | 表单 `username`、`password`，成功 200 并下发 `sessionId` Cookie |
| POST | `/api/logout` | 删除 Redis 会话并清除 Cookie |
| GET | `/api/profile` | 需登录 Cookie，返回用户名、注册时间、是否命中缓存 |
| GET | `/`、`/index.html`、`/static/*` | 前端与静态资源 |

POST 接口使用 `application/x-www-form-urlencoded`，不是 JSON：

```bash
curl -i -c cookies.txt -X POST http://127.0.0.1:8080/api/login \
  -d 'username=alice&password=pass123456'
curl -b cookies.txt http://127.0.0.1:8080/api/profile
```

## 单元测试

Linux 上：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target unit_tests -j
./build/unit_tests
```

Windows（MinGW，已验证纯模块可编译运行）：

```bash
g++ -std=c++17 -O2 -Wall -Wextra -Iinclude tests/unit_tests.cpp ^
  src/Config.cpp src/Logger.cpp src/ThreadPool.cpp src/TimerManager.cpp ^
  src/HttpMessage.cpp src/HttpParser.cpp -o tests/unit_tests.exe -pthread
tests/unit_tests.exe
```

## 架构简述

```text
           ┌────────────── 主线程（事件循环）──────────────┐
           │ epoll_wait → accept / recv / send / HTTP 解析  │
           │ 就绪请求 → 线程池有界队列；队列满 → pending_    │
           └───────────────┬──────────────────────────────┘
                           │ 提交请求
                 ┌─────────▼─────────┐
                 │  固定线程池（4线程）│  路由/业务/MySQL/Redis/静态文件读取
                 └─────────┬─────────┘
                           │ 业务结果封装成 Action，写入队列 + eventfd 唤醒
           ┌───────────────▼──────────────┐
           │ 主线程 processActions：序列化/ │
           │ 写缓冲/长连接/优雅关闭         │
           └──────────────────────────────┘
 定时器线程：最小堆 + 惰性删除，到期的连接投递 Close Action
```

更详细的知识点讲解见 [docs/03-项目知识点讲解.md](docs/03-项目知识点讲解.md)。

## 部署到云服务器（不需要先传 GitHub）

把项目目录打包后上传到服务器即可（不需要 Git 仓库）：

```bash
# 本地 Linux / Windows PowerShell 均可用 scp（把路径换成你的）
# 例如在 Windows Git Bash 中：
tar czf epoll-webserver.tar.gz epoll-webserver
scp epoll-webserver.tar.gz ubuntu@你的服务器IP:/home/ubuntu/
ssh ubuntu@你的服务器IP

# 服务器上
tar xzf epoll-webserver.tar.gz
cd epoll-webserver
sudo bash scripts/setup_ubuntu.sh
sudo mysql < sql/init.sql
bash scripts/build.sh
./build/webserver config.ini
```

- 云服务器安全组要放行你使用的端口（例如 8080）；系统防火墙如启用也要放行。
- 后台运行可用 `nohup ./build/webserver config.ini > server.log 2>&1 &`，或写 systemd unit；详细步骤与 Nginx/域名备案说明见 `docs/01-配置与部署.md`。
- 只有使用域名 + 80/443 网站对外提供服务时，中国大陆云服务器才需要 ICP 备案；用 `IP:端口` 做演示通常不需要，具体以云厂商规则为准。
- 公网演示时请修改默认的 MySQL 密码 `webapp_pass`，并考虑 Redis 设置密码、限制数据库只监听本机。

## 已知限制与安全说明（面试时主动说清）

- 这是教学/面试 demo，不是生产级服务器：没有 TLS/HTTPS，Cookie 没有 `Secure` 标志；生产环境应在前置 Nginx/证书层解决 HTTPS。
- 密码哈希使用 MySQL `SHA2(password, 256)`（无盐），仅用于演示；生产应使用 bcrypt/Argon2 或带随机盐的慢哈希，并改为参数化查询/预编译语句。
- 只支持 HTTP/1.1 `Content-Length` 请求体，不支持 `Transfer-Encoding: chunked`（返回 501）。
- Redis 客户端使用一条连接 + 互斥锁串行访问，高并发下会成为瓶颈；可扩展为每个工作线程一条连接或连接池。
- 定时器采用“每次刷新都插入新堆项 + 惰性删除”的策略，持续刷新的长连接可能产生短期堆项增长；后续可改为堆内索引更新。
- 静态文件通过读取文件后再发送，未使用 `sendfile` 零拷贝；可进一步优化。
- `/api/health` 只表示进程存活，不探测 MySQL/Redis。

## 简历表述与代码实现核对

如果简历引用本项目，请保持以下描述与实际代码一致：

- 事件循环线程负责 `accept`、读写和 HTTP 解析；线程池工作线程负责路由和业务逻辑（MySQL / Redis / 静态文件读取），不直接操作 socket。
- MySQL 连接池由构造注入创建，使用互斥锁、条件变量和 RAII 连接守卫；不是单例，也没有双检锁。
- 性能数字必须使用自己机器上的 `wrk` 实测结果，并注明环境、并发和接口。

## 文档

- [配置与部署](docs/01-配置与部署.md)
- [常见坑与排错](docs/02-常见坑与排错.md)
- [项目知识点讲解](docs/03-项目知识点讲解.md)
- [VMware Ubuntu 部署全流程](docs/04-VMware-Ubuntu部署全流程.md)
- [GitHub 上传与更新命令](docs/05-GitHub上传命令.md)
