#!/bin/bash
# 在沒有螢幕的機器上玩圖形版：虛擬螢幕（Xvfb）跑 client_gui，再用 noVNC 串流到瀏覽器。
# 只是試玩用的工具，跟專題本身的程式無關；需要 Xvfb、x11vnc、websockify、noVNC（/usr/share/novnc）。
#
# 用法（在專案根目錄）：
#   scripts/web_play.sh start [對手]   對手：bot（預設，本機開一個 bot 對打）或 none（自己找人連進來）
#   scripts/web_play.sh stop
#
# 網頁只聽 Tailscale 的位址（自己的裝置才連得到），VNC 本身只聽本機，所以沒有設 VNC 密碼。
set -u
cd "$(dirname "$0")/.."

DISP=:98
VNC_PORT=5998
WEB_PORT=6082
GAME_PORT=9527
RUN=build/web_play
BIND=${WEB_BIND:-$(tailscale ip -4 2>/dev/null | head -1)}

start_bg() { # 名稱 指令...
    local name=$1
    shift
    "$@" >"$RUN/$name.log" 2>&1 &
    echo $! >"$RUN/$name.pid"
}

stop_all() {
    for f in "$RUN"/*.pid; do
        [ -e "$f" ] || continue
        kill "$(cat "$f")" 2>/dev/null
        rm -f "$f"
    done
}

case "${1:-}" in
start)
    if [ -z "$BIND" ]; then
        echo "找不到 Tailscale 位址；可以用 WEB_BIND=位址 指定網頁要聽哪個位址" >&2
        exit 1
    fi
    [ -x bin/client_gui ] || { echo "沒有 bin/client_gui，先 make（要有 raylib）" >&2; exit 1; }
    mkdir -p "$RUN"
    stop_all
    opponent=${2:-bot}

    start_bg server ./bin/server "$GAME_PORT"
    start_bg xvfb Xvfb "$DISP" -screen 0 1280x800x24 -nolisten tcp
    sleep 0.5
    start_bg gui env DISPLAY="$DISP" ./bin/client_gui -n Me -c 127.0.0.1 "$GAME_PORT"
    if [ "$opponent" = bot ]; then
        sleep 1
        start_bg bot ./bin/client -n Bot -j 1 -b -d 800 -t 127.0.0.1 "$GAME_PORT"
    fi
    start_bg x11vnc x11vnc -display "$DISP" -rfbport "$VNC_PORT" -localhost -nopw -forever -shared -quiet
    sleep 0.5
    start_bg web websockify --web=/usr/share/novnc "$BIND:$WEB_PORT" "localhost:$VNC_PORT"
    sleep 0.5

    echo "瀏覽器打開：http://$BIND:$WEB_PORT/vnc.html?autoconnect=1&resize=scale"
    [ "$opponent" = bot ] && echo "對手是本機的 bot（房間 1）" || echo "對手用 ./bin/client_gui -n 名字 -j 1 $BIND 連進來"
    echo "結束：scripts/web_play.sh stop（log 在 $RUN/）"
    ;;
stop)
    stop_all
    echo "已停止"
    ;;
*)
    sed -n '2,9p' "$0"
    exit 1
    ;;
esac
