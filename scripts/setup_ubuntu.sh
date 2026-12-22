#!/usr/bin/env bash
# Ubuntu 22.04 / 24.04 一键安装依赖（可选脚本，自己逐条执行也可以）
set -euo pipefail

sudo apt update
sudo apt install -y build-essential cmake libmysqlclient-dev \
    mysql-server redis-server curl wrk

sudo systemctl enable --now mysql redis-server
echo "依赖安装完成。接下来执行："
echo "  sudo mysql < sql/init.sql"
echo "  bash scripts/build.sh"
echo "  ./build/webserver config.ini"
