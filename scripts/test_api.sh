#!/usr/bin/env bash
# 端到端接口冒烟测试：注册 -> 登录 -> 个人资料 -> 退出 -> 未登录访问
set -euo pipefail

BASE="${1:-http://127.0.0.1:8080}"
COOKIE_JAR="$(mktemp)"
OUT_TMP="$(mktemp)"
USER="demo_$(date +%s)_$RANDOM"
PASS="pass123456"

cleanup() { rm -f "$COOKIE_JAR" "$OUT_TMP"; }
trap cleanup EXIT

echo "== health =="
curl -sS "$BASE/api/health"; echo

echo "== static =="
curl -sS -o /dev/null -w "GET / -> %{http_code}, %{content_type}\n" "$BASE/"

echo "== register ($USER) =="
curl -sS -X POST "$BASE/api/register" \
  -H 'Content-Type: application/x-www-form-urlencoded' \
  --data-urlencode "username=$USER" --data-urlencode "password=$PASS"; echo

echo "== login =="
curl -sS -c "$COOKIE_JAR" -X POST "$BASE/api/login" \
  -H 'Content-Type: application/x-www-form-urlencoded' \
  --data-urlencode "username=$USER" --data-urlencode "password=$PASS"; echo

echo "== profile（第一次：MySQL） =="
curl -sS -b "$COOKIE_JAR" "$BASE/api/profile"; echo

echo "== profile（第二次：Redis 缓存） =="
curl -sS -b "$COOKIE_JAR" "$BASE/api/profile"; echo

echo "== logout =="
curl -sS -b "$COOKIE_JAR" -X POST "$BASE/api/logout"; echo

echo "== profile after logout（应 401） =="
curl -sS -o "$OUT_TMP" -w "%{http_code}\n" -b "$COOKIE_JAR" "$BASE/api/profile" || true
cat "$OUT_TMP"; echo
