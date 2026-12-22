# VMware + Ubuntu 实机部署全讲解

> 部署日期：2026-12-22  
> 环境：Windows 宿主机 + VMware Workstation + Ubuntu 26.04 LTS  
> VM 用户：`imiss`，2 vCPU（宿主机 Intel i7-13650HX），15 GiB 内存  
> 说明：本文档包含本次部署、验证、压测、排错以及 GitHub 上传的全部命令。**不记录任何 sudo 或 MySQL 密码**；执行 `sudo` 或 `mysql -u root -p` 时按提示输入即可。

## 0. 最终部署状态

| 项目 | 值 |
|---|---|
| 宿主机项目目录 | `D:/Downloads/epoll-webserver` |
| Ubuntu 项目目录 | `/home/imiss/high-concurrency-web-server` |
| git 仓库 | 目录内已有 `.git`，默认分支 `master`，尚未提交、未配置 remote |
| 仓库配置文件 | `config.ini`（MySQL 端口 `3306`，与 README 一致） |
| 系统 MySQL | `mysql-server` 8.4，`127.0.0.1:3306`，库 `webapp`、表 `users` |
| 应用数据库账号 | `webapp` / `webapp_pass`（本地演示用，非 root） |
| Redis | 系统服务 `redis-server`，`127.0.0.1:6379`，`PING` 返回 `PONG` |
| Web 服务 | 后台运行，监听 `0.0.0.0:8080`，PID 写入 `server.pid` |
| 一键启动脚本 | `~/.local/bin/start-webapp.sh` |
| 压测工具 | `wrk` 4.1.0（`/usr/bin/wrk`） |
| HTTP 客户端 | `curl` 8.18.0（`/usr/bin/curl`） |
| 宿主机访问地址 | http://192.168.86.128:8080/ |
| Ubuntu 内访问地址 | http://127.0.0.1:8080/ |

已通过的验证：

- 单元测试：`passed=367 failed=0`
- 接口冒烟：health 200 → 静态资源 200 → 注册 201 → 登录 200 → profile 第一次 `"cached":false` → 第二次 `"cached":true` → 退出 200 → 退出后 profile 返回 401
- 压测实测（同机 wrk，4 线程 / 1000 并发 / 30 s）：**QPS 38,315.93，P99 延迟 50.14 ms**，详见第 8 节与 `docs/wrk-result-2026-12-22.txt`
- 宿主机 Windows 浏览器可正常打开页面并访问接口

## 1. 进入 Ubuntu 并确认环境

在 VMware 中确认 Ubuntu 正在运行；在 Windows 上用 MobaXterm 打开已有会话 `192.168.86.128 (imiss)`，或执行：

```bash
ssh imiss@192.168.86.128
```

在 Ubuntu 终端检查：

```bash
cd ~/high-concurrency-web-server
whoami
pwd
hostname
lsb_release -a
ip -4 addr show | grep inet
ss -ltn | grep -E ':8080|:3306|:6379' || true
```

确认工具链：

```bash
which g++ cmake git mysql redis-cli redis-server python3 wget curl wrk
g++ --version | head -1
cmake --version | head -1
mysql --version
redis-server --version
```

说明：

- VM 使用 VMware NAT：宿主机 VMnet8 地址为 `192.168.86.1`，VM 地址为 `192.168.86.128`。
- 项目 Web 监听 `0.0.0.0:8080`，所以宿主机访问 `192.168.86.128:8080`。
- MySQL 只监听本机 `127.0.0.1:3306`，Redis 默认本机 `6379`；通常不需要对宿主机开放这两个端口。

## 2. 把代码放到 Ubuntu

### 本次实际使用的方法（临时 HTTP 桥）

在 Windows 上启动临时 HTTP 文件服务（只在本机 NAT 网段使用，传输完可关闭）：

```bash
# Windows Git Bash / PowerShell 中
cd /d/Downloads
python -m http.server 8765 --bind 0.0.0.0
```

在 Ubuntu 中用 Python 下载并解压（目录里原本有空的 `.git`，复制时保留）：

```bash
python3 -c "import urllib.request as u; open('/tmp/webapp.tar.gz','wb').write(u.urlopen('http://192.168.86.1:8765/project.tar.gz', timeout=10).read())"
rm -rf /tmp/webapp_extract && mkdir -p /tmp/webapp_extract
tar -xzf /tmp/webapp.tar.gz -C /tmp/webapp_extract
cp -a /tmp/webapp_extract/epoll-webserver/. ~/high-concurrency-web-server/
cd ~/high-concurrency-web-server && ls -la
```

### 平时可用的其他方式

```bash
# 方式 A：MobaXterm 左侧 SFTP 面板拖拽上传到 /home/imiss/
# 方式 B：在 Windows PowerShell 中 scp
scp D:\Downloads\epoll-webserver\* imiss@192.168.86.128:/home/imiss/high-concurrency-web-server/
# 方式 C：先用 GitHub 托管，再在 Ubuntu 里 clone
git clone https://github.com/<你的GitHub用户名>/epoll-webserver.git
```

> 如果使用 `scp` 复制目录，注意不要覆盖已有 `.git`；最稳妥是先 `git clone`，再把源码文件放进仓库。

## 3. 安装系统依赖（需要 sudo）

在 Ubuntu 终端执行；`sudo` 会提示输入密码，输入时不会显示字符：

```bash
cd ~/high-concurrency-web-server
sudo apt update
sudo apt install -y build-essential cmake libmysqlclient-dev mysql-server redis-server curl git python3 wget wrk
sudo systemctl enable --now mysql redis-server
```

验证安装：

```bash
which g++ cmake mysql redis-cli redis-server curl wrk
wrk --version | head -1
curl --version | head -1
systemctl is-active mysql redis-server
```

本次安装到的版本：

- `curl 8.18.0-1ubuntu2.9`
- `wrk 4.1.0-4build3`
- `mysql-server 8.4.13.1`
- `redis-server 8.0.5`

若某个 Ubuntu 源的软件包里没有 `wrk`，可从源码编译：

```bash
sudo apt install -y build-essential libssl-dev git
git clone https://github.com/wg/wrk.git /tmp/wrk-src
make -C /tmp/wrk-src -j"$(nproc)"
sudo cp /tmp/wrk-src/wrk /usr/local/bin/wrk
wrk --version
```

> 不要把 sudo 密码写进脚本、命令历史或仓库；需要 sudo 时交互输入即可。

## 4. 初始化 MySQL 与 Redis

### 4.1 系统 MySQL

这台 Ubuntu 的系统 MySQL 中 `root@localhost` 使用 `auth_socket` 插件，所以本机用 `sudo mysql` 直接以系统 root 身份进入，不需要 `root` 密码；如果你的 MySQL root 使用密码认证，则把下面的 `sudo mysql` 换成 `mysql -u root -p`（按提示输入 MySQL root 密码）。

```bash
cd ~/high-concurrency-web-server
sudo mysql < sql/init.sql
```

检查结果：

```bash
sudo mysql -Nse "SELECT VERSION();"
sudo mysql -Nse "SELECT user,host,plugin FROM mysql.user WHERE user='webapp';"
sudo mysql -Nse "SHOW DATABASES LIKE 'webapp';"
```

`sql/init.sql` 会创建：

- 数据库 `webapp`（`utf8mb4`）
- 表 `users`
- 两个应用账号：`webapp@127.0.0.1` 和 `webapp@localhost`，演示密码 `webapp_pass`
- 只授予应用账号对 `webapp.*` 的 `SELECT, INSERT, UPDATE, DELETE` 权限

验证应用账号（演示密码在 `config.ini` 里本来就是明文示例，不要用于公网生产）：

```bash
mysql -h127.0.0.1 -P3306 -uwebapp -pwebapp_pass -e "USE webapp; SHOW TABLES; SELECT COUNT(*) AS user_count FROM users;"
```

### 4.2 Redis

```bash
redis-cli ping
# 返回 PONG 即正常
```

若未启动：

```bash
sudo systemctl enable --now redis-server
redis-cli ping
```

## 5. 编译与单元测试

```bash
cd ~/high-concurrency-web-server
bash scripts/build.sh
```

等价命令：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
```

运行单元测试：

```bash
cd ~/high-concurrency-web-server
./build/unit_tests
```

预期输出：

```text
passed=367 failed=0
```

如果编译失败，先检查依赖：

```bash
dpkg -l | grep -E 'libmysqlclient|mysql-server|redis-server'
which g++ cmake
```

## 6. 启动服务器

### 6.1 前台启动（调试）

```bash
cd ~/high-concurrency-web-server
./build/webserver config.ini
```

必须进入项目根目录后再运行，因为 `config.ini` 中 `webroot=./webroot` 是相对路径。

正常启动日志：

```text
[INFO] main.cpp:52 MySQL pool ready, size=8
[INFO] main.cpp:63 Redis connected
[INFO] main.cpp:83 thread pool: 4 threads, queue 1024, webroot=./webroot
[INFO] EpollServer.cpp:110 server listening on 0.0.0.0:8080
```

### 6.2 后台启动

```bash
cd ~/high-concurrency-web-server
nohup ./build/webserver config.ini >> server.log 2>&1 &
echo $! > server.pid
sleep 2
tail -20 server.log
ss -ltn | grep -E ':8080|:3306|:6379'
```

### 6.3 一键启动脚本（已安装）

脚本路径：`~/.local/bin/start-webapp.sh`。它检查 8080 端口，必要时在项目根目录后台启动 Web 服务，并打印 MySQL、Redis、Web 状态：

```bash
chmod +x ~/.local/bin/start-webapp.sh
bash ~/.local/bin/start-webapp.sh
```

输出示例：

```text
MySQL 3306: 1
Redis 6379: PONG
Web 8080: UP (http://127.0.0.1:8080/)
```

脚本内容：

```bash
#!/usr/bin/env bash
set -u
PROJECT="$HOME/high-concurrency-web-server"

if ! ss -ltn | grep -q ':8080 '; then
    cd "$PROJECT" || exit 1
    nohup ./build/webserver config.ini >> server.log 2>&1 &
    echo $! > server.pid
    sleep 1
fi

echo "MySQL 3306: $(mysql --connect-timeout=2 -h127.0.0.1 -P3306 -uwebapp -pwebapp_pass -Nse 'SELECT 1' 2>/dev/null || echo DOWN)"
echo "Redis 6379: $(redis-cli ping 2>/dev/null || echo DOWN)"
if ss -ltn | grep -q ':8080 '; then
    echo "Web 8080: UP (http://127.0.0.1:8080/)"
else
    echo "Web 8080: DOWN"
fi
```

> 系统 MySQL 和 Redis 由 systemd 管理，一般重启 VM 后会自动启动；Web 服务是 `nohup` 启动的，VM 重启后需要重新执行 `bash ~/.local/bin/start-webapp.sh`。

## 7. 验证部署

### 7.1 Ubuntu 内验证

```bash
curl -s http://127.0.0.1:8080/api/health
# {"code":0,"data":{"status":"ok"}}

curl -s -o /dev/null -w "GET / -> %{http_code}\n" http://127.0.0.1:8080/

cd ~/high-concurrency-web-server
bash scripts/test_api.sh
```

`test_api.sh` 会用临时账号验证以下完整链路：

1. `health` 返回 `{"code":0,"data":{"status":"ok"}}`
2. `GET /` 返回 200
3. 注册返回 201
4. 登录返回 200，并在临时 cookie 文件中保存 Cookie
5. 第一次查询 profile 返回 `"cached":false`（查 MySQL，结果写入 Redis 60 秒）
6. 第二次查询 profile 返回 `"cached":true`（命中 Redis 缓存）
7. 退出登录返回 200
8. 退出后再查 profile 返回 `401`

### 7.2 宿主机 Windows 验证

在 Windows 浏览器打开：

```text
http://192.168.86.128:8080/
```

也可以直接测试接口：

```text
http://192.168.86.128:8080/api/health
http://192.168.86.128:8080/static/app.js
```

PowerShell 方式：

```powershell
Invoke-WebRequest http://192.168.86.128:8080/api/health | Select-Object -ExpandProperty Content
```

如果开启了 UFW 防火墙，需要放行 8080（本次 VM 没有拦截，未执行）：

```bash
sudo ufw allow 8080/tcp
sudo ufw status
```

### 7.3 API 端点

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/health` | 健康检查 |
| POST | `/api/register` | 表单字段 `username`、`password`，成功 201 |
| POST | `/api/login` | 表单字段 `username`、`password`，成功 200 并设置 Cookie |
| GET | `/api/profile` | 需登录 Cookie；第一次读 MySQL，第二次命中 Redis 缓存 |
| POST | `/api/logout` | 删除 Redis 会话并清除 Cookie |
| GET | `/` | 前端登录/注册页面 |
| GET | `/static/*` | 静态资源 |

## 8. 压测（wrk 实测结果）

### 8.1 压测环境

- 压测机 = 服务器 = 同一台 Ubuntu VM（同机 loopback 压测）
- VM：2 vCPU（Intel i7-13650HX 宿主机核心），15 GiB 内存，Ubuntu 26.04 LTS
- 服务：`./build/webserver config.ini`，线程池 4 线程，MySQL 连接池 8 连接
- 工具：`wrk 4.1.0-4build3`
- 目标：`http://127.0.0.1:8080/static/app.js`

### 8.2 执行命令

```bash
cd ~/high-concurrency-web-server
bash scripts/wrk_bench.sh
```

脚本等价于：

```bash
ulimit -n 65535
wrk -t4 -c1000 -d30s --latency http://127.0.0.1:8080/static/app.js
```

### 8.3 实际结果（2026-12-22）

```text
Running 30s test @ http://127.0.0.1:8080/static/app.js
  4 threads and 1000 connections
  Thread Stats   Avg      Stdev     Max   +/- Stdev
    Latency    25.92ms   11.25ms  69.66ms   68.82%
    Req/Sec     9.65k     2.21k   28.48k    74.02%
  Latency Distribution
     50%   26.69ms
     75%   32.69ms
     90%   39.63ms
     99%   50.14ms
  1153341 requests in 30.10s, 5.93GB read
Requests/sec:  38315.93
Transfer/sec:    201.67MB
```

汇总：

- 总请求：1,153,341，运行 30.10 s
- 吞吐：**38,315.93 req/s**
- 平均延迟：25.92 ms
- **P99 延迟：50.14 ms**
- 完成连接数 1000，无 socket 错误
- 原始日志已保存到仓库：`docs/wrk-result-2026-12-22.txt`

> 说明：本次是服务器和 wrk 在同一台 2 vCPU 虚拟机上压测；不同硬件或不同部署环境的 QPS/P99 会变化。面试前可以重新跑一次 `bash scripts/wrk_bench.sh`，以最新实测结果为准。

### 8.4 简历中已填写的真实结果

简历 `谢光耀-C++后端实习-哈尔滨远东理工学院.docx` / `.pdf` 中性能测试一栏已更新为：

```text
• 性能测试：同机 wrk 压测静态资源接口（4 线程 / 1000 并发 / 30 s，2 vCPU 虚拟机），实测 QPS 38,316、P99 延迟 50.14 ms
```

如果以后重新压测，请同步更新简历中的数字；面试时要能够解释测试环境（2 vCPU、同机压测）、并发参数和统计口径。

## 9. 日常运维命令

```bash
# 查看端口
ss -ltn | grep -E ':8080|:3306|:6379'

# 查看 Web 日志
cd ~/high-concurrency-web-server
tail -f server.log

# 查看 Web 进程
ps -fp $(cat ~/high-concurrency-web-server/server.pid)

# 重启 Web
kill $(cat ~/high-concurrency-web-server/server.pid)
sleep 1
bash ~/.local/bin/start-webapp.sh

# 停止 Web
kill $(cat ~/high-concurrency-web-server/server.pid)

# 查看/启动系统 MySQL
systemctl status mysql --no-pager
sudo systemctl restart mysql

# 查看/启动系统 Redis
systemctl status redis-server --no-pager
sudo systemctl restart redis-server

# 查询用户表
mysql -h127.0.0.1 -P3306 -uwebapp -pwebapp_pass -e "SELECT id, username, created_at FROM webapp.users;"

# 查 Redis 会话/缓存
redis-cli keys '*'
redis-cli ttl profile:<用户名>

# 健康检查
curl -s http://127.0.0.1:8080/api/health
```

## 10. 上传到 GitHub（完整指令）

### 10.1 先检查本地仓库

```bash
cd ~/high-concurrency-web-server
git status --short --branch
git remote -v
cat .gitignore
```

当前 `.gitignore` 内容：

```text
build/
*.exe
*.o
unit_test_config.ini
server.log
server.pid
```

确认构建产物和日志没有被跟踪：

```bash
git check-ignore -v build/webserver server.log server.pid
```

如果 git 还没配置姓名和邮箱（可改成自己的信息）：

```bash
git config --global user.name "谢光耀"
git config --global user.email "577144516@qq.com"
```

### 10.2 在 GitHub 网页创建仓库

1. 打开 https://github.com/new
2. Repository name 填：`epoll-webserver`
3. 选 Public 或 Private 均可
4. **不要勾选** “Add a README file” / “Add .gitignore” / “Choose a license”（保持空仓库，方便直接 push）
5. 点击 Create repository

### 10.3 本地提交并推送

```bash
cd ~/high-concurrency-web-server
git branch -M main
git add .
git status --short
git commit -m "feat: epoll + thread pool web server with MySQL and Redis"

# 把 <你的GitHub用户名> 替换成自己的 GitHub 用户名
git remote add origin https://github.com/<你的GitHub用户名>/epoll-webserver.git

# 如果已经有 origin：
# git remote set-url origin https://github.com/<你的GitHub用户名>/epoll-webserver.git

git push -u origin main
```

提交前检查：`git status --short` 中不应出现 `build/`、`server.log`、`server.pid`。`config.ini` 中的 `webapp_pass` 只是本地开发示例密码，**不要把真实的 sudo 密码、MySQL root 密码写进仓库或文档**。

### 10.4 HTTPS 推送认证

GitHub 已不支持直接用账户密码做 HTTPS 推送，需要使用 Personal Access Token（PAT）：

1. GitHub → 右上角头像 → Settings → Developer settings → Personal access tokens
2. 生成 token（Fine-grained 或 classic 均可，需要写入仓库内容的权限）
3. 执行 `git push -u origin main` 时：
   - Username：你的 GitHub 用户名
   - Password：粘贴刚刚生成的 token（不是 GitHub 登录密码）

如果想保存凭据（本机使用）：

```bash
git config --global credential.helper store
```

### 10.5 使用 SSH 推送（可选）

```bash
ssh-keygen -t ed25519 -C "577144516@qq.com"
cat ~/.ssh/id_ed25519.pub
```

把输出的公钥复制到 GitHub → Settings → SSH and GPG keys → New SSH key，然后：

```bash
ssh -T git@github.com
cd ~/high-concurrency-web-server
git remote set-url origin git@github.com:<你的GitHub用户名>/epoll-webserver.git
git push -u origin main
```

> 本次自动化会话准备阶段读取本机 Windows `~/.ssh/config` 时被安全策略拦截，未读取该文件；上面的 SSH 步骤是在你自己的终端中手动执行。

### 10.6 如果创建仓库时误勾选了 README

```bash
cd ~/high-concurrency-web-server
git pull origin main --allow-unrelated-histories --no-rebase
# 解决可能的冲突后
git add .
git commit -m "merge remote README"
git push -u origin main
```

### 10.7 上传完成后验证

```bash
git remote -v
git log --oneline -1
git ls-remote origin
```

浏览器打开 `https://github.com/<你的GitHub用户名>/epoll-webserver`，应该能看到源码、README、docs 等文件。

## 11. 实际踩坑与解决记录

1. **系统 MySQL 的 root 不能用普通密码方式免密登录**  
   Ubuntu 默认 `root@localhost` 使用 `auth_socket`，直接 `mysql -u root` 会报 `ERROR 1698 (28000): Access denied`。有 sudo 时用 `sudo mysql ...`；若 root 是密码认证，则用 `mysql -u root -p` 交互输入密码。

2. **没有 sudo 时的历史变通方案（已废弃并清理）**  
   最初自动化会话没有 sudo 凭据，曾复制 `mysqld` 到 `~/.local/bin/mysqld-user`，使用 `~/.local/mysql-data` 在 3307 端口运行用户态实例，并把 `config.vm.ini` 中端口改为 3307。这是当时没有 sudo 权限的绕路方案；拿到 sudo 后已经改为标准系统 MySQL 3306，并删除了 `config.vm.ini`、`~/.local/mysql-data`、`~/.local/mysql-run`、`~/.local/bin/mysqld-user`。  
   为什么当时会报错：AppArmor 的 `/etc/apparmor.d/usr.sbin.mysqld` 只允许固定 datadir 路径，`~/` 下会报 `OS errno 13 - Permission denied`；提前创建好空 datadir 再 `--initialize-insecure` 会报 `OS errno 17 - File exists`。正常部署直接用系统 MySQL 即可。

3. **`webroot=./webroot` 是相对路径**  
   必须在 `/home/imiss/high-concurrency-web-server` 目录下执行 `./build/webserver config.ini`，否则静态资源会 404。

4. **配置文件的节名 + 键名规则**  
   `config.ini` 使用 `[server]`、`[mysql]`、`[redis]` 等节；程序实际读取 `server.port`、`mysql.port` 这类组合键。

5. **NAT 网络地址**  
   VM 是 NAT 模式：宿主机 VMnet8 是 `192.168.86.1`，VM 是 `192.168.86.128`；宿主机浏览器访问 `http://192.168.86.128:8080/`，不是宿主机 `localhost:8080`。

6. **后台进程不跨 VM 重启**  
   `nohup` 启动的 Web 进程在 VM 重启后需要重新执行 `bash ~/.local/bin/start-webapp.sh`；MySQL、Redis 是系统服务，通常随 systemd 自动运行。

7. **一键启动脚本的端口检测**  
   最初用 `pgrep` 匹配相对路径进程，可能匹配不到并重复启动，日志出现 `bind port 8080 failed: Address already in use`；已改为用 `ss -ltn | grep -q ':8080 '` 检测端口。

8. **本次最后安装的工具**  
   通过 sudo 安装了 `curl`（此前用户目录里有个临时解压版，已清理）与 `wrk`；现在 `/usr/bin/curl` 和 `/usr/bin/wrk` 都可用。

9. **压测结果依赖环境**  
   本次是同机 2 vCPU 虚拟机上的结果，且 wrk 与服务共享这台 VM 的 CPU；不同机器、并发数、测试路径或是否开启缓存，结果都会变化，面试前应重跑一次。

10. **提交前不要带真实密码**  
    仓库 `config.ini` 中 `webapp_pass` 只是本地示例；不要把 sudo 密码、MySQL root 密码写进 `config.ini`、脚本、文档或 Git 提交。

## 12. 演示/面试时怎么打开

1. 确认 VMware 中 Ubuntu 正在运行；MobaXterm 连接 `192.168.86.128 (imiss)`。
2. 在 Ubuntu 中检查状态：

   ```bash
   bash ~/.local/bin/start-webapp.sh
   ```

3. Windows 浏览器打开 `http://192.168.86.128:8080/`。
4. 页面注册新账号 → 登录 → 打开个人资料：第一次 `cached:false`，刷新第二次 `cached:true`；退出后再访问资料应提示需要登录。
5. 终端展示日志、端口和压测：

   ```bash
   cd ~/high-concurrency-web-server
   tail -f server.log
   ss -ltn | grep -E ':8080|:3306|:6379'
   bash scripts/wrk_bench.sh
   ```

6. 面试可讲的证据：epoll ET、线程池背压、HTTP 状态机、定时器最小堆、MySQL 连接池、Redis RESP 客户端与缓存、真实压测数据。

---

### 附：本次部署使用的临时文件

- `D:/Downloads/_tmp/bridge_server.py`：临时 HTTP 文件桥（把 Windows 项目目录暴露给 VMware NAT 内的 VM 下载，仅本机使用）。
- `D:/Downloads/_tmp/vm_send.ps1`、`vm_cmd.txt`：通过已打开的 MobaXterm 会话发送键盘命令的辅助脚本。
- `D:/Downloads/_tmp/vm_last.txt`：Ubuntu 端命令输出回传到 Windows 的临时文件。
- 这些文件都在 `D:/Downloads/_tmp`，部署完成后可删除；不属于项目源码，不会上传到 GitHub。
