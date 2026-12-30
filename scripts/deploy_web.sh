#!/bin/bash
# 把網頁版部署在這台機器上，讓自己的裝置隨時用瀏覽器打開來玩。
# server 只聽 Tailscale 的位址（自己的裝置才連得到）；同一個 server 也接受 TCP 版 client。
#
# 用法（在專案根目錄）：
#   scripts/deploy_web.sh start     編譯（含網頁版）並在背景啟動 server
#   scripts/deploy_web.sh restart   改完程式後重新編譯、重啟；瀏覽器重新整理就是新版本
#   scripts/deploy_web.sh stop
#   scripts/deploy_web.sh status
set -u
cd "$(dirname "$0")/.."

RUN=run/deploy  # 不放在 build/：make clean 會把 pid 檔一起刪掉
PIDF=$RUN/server.pid
BIND=${WEB_BIND:-$(tailscale ip -4 2>/dev/null | head -1)}
GAME_PORT=9527
WEB_PORT=9528
TURN_LIMIT=${TURN_LIMIT:-60}  # 每次操作的限時（秒），0 是不限時

running() { [ -f "$PIDF" ] && kill -0 "$(cat "$PIDF")" 2>/dev/null; }

build() {
    make >/dev/null || { echo "make 失敗" >&2; exit 1; }
    if [ -f ~/emsdk/emsdk_env.sh ]; then
        # shellcheck disable=SC1090
        source ~/emsdk/emsdk_env.sh >/dev/null 2>&1
    fi
    make web || { echo "make web 失敗（Emscripten 和網頁版 raylib 裝好了嗎？見 README）" >&2; exit 1; }
}

start() {
    [ -n "$BIND" ] || { echo "找不到 Tailscale 位址；可以用 WEB_BIND=位址 指定" >&2; exit 1; }
    mkdir -p "$RUN"
    nohup ./bin/server -b "$BIND" -w "$WEB_PORT" -T "$TURN_LIMIT" "$GAME_PORT" >"$RUN/server.log" 2>&1 &
    echo $! >"$PIDF"
    sleep 0.5
    if ! running; then
        echo "server 沒有起來，看 $RUN/server.log：" >&2
        tail -5 "$RUN/server.log" >&2
        exit 1
    fi
    echo "網頁版：http://$BIND:$WEB_PORT/?name=你的暱稱"
    echo "TCP 版：./bin/client_gui -n 名字 $BIND $GAME_PORT"
}

stop() {
    if running; then
        kill "$(cat "$PIDF")"
        echo "已停止"
    fi
    rm -f "$PIDF"
}

case "${1:-}" in
start)
    if running; then
        echo "已經在跑了（要更新請用 restart）"
        exit 0
    fi
    build
    start
    ;;
restart)
    build
    stop
    start
    ;;
stop) stop ;;
status)
    if running; then echo "執行中（pid $(cat "$PIDF")），log：$RUN/server.log"; else echo "沒有在跑"; fi
    ;;
*)
    sed -n '2,10p' "$0"
    exit 1
    ;;
esac
