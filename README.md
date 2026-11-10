# 戰棋 (warchess)

1v1 線上小隊戰術遊戲。設計見 [docs/design.md](docs/design.md)。

## 目錄

| 路徑 | 內容 |
| --- | --- |
| `common/` | `game.*` 規則模組、`protocol.*` 協定解析與組裝；client 和 server 共用 |
| `server/` | `match.*` 對局狀態機與擲骰（不碰網路）、`lobby.*` 大廳／房間／指令分派、`outbox.*` 待送佇列、`main.c` accept 與 thread |
| `client/` | `conn.*` 網路 thread 與佇列、`session.*` 本地狀態與送出前驗證、`app.*` 主迴圈共用部分、`tui.c` 文字模式、`gui.c` raylib 畫面、`bot.*` 自動下棋 |
| `tests/` | `test_game.c` 不需要網路的單元測試、`test_server.c` 啟動真的 server 的整合測試、`test_client.c` client 測試、`spawn.*` 啟動 server 的工具 |
| `maps/` | 地圖檔，server 和 client 都讀 |

## 編譯與測試

都在專案根目錄下執行（程式用相對路徑讀 `maps/`）。

```bash
make          # 產生 bin/server、bin/client（文字版）；有 raylib 時再加 bin/client_gui
make test     # 單元測試（500 場模擬對戰）＋整合測試（啟動 server，20 場網路對戰與驗收情境）
make asan     # 開 AddressSanitizer／UBSan 跑測試
make tsan     # 開 ThreadSanitizer 檢查 server 的 race condition
```

整合測試的 server log 寫在 `build/test_server.log`。

## 手動測試

```bash
./bin/server -t 0 9527
```

```bash
nc 127.0.0.1 9527
```

server 參數：

| 參數 | 意思 | 預設 |
| --- | --- | --- |
| `-t` | 心跳逾時秒數 | 10 |
| `-T` | 每次啟動的限時秒數 | 45 |
| `-g` | 對局中斷線保留席位的秒數 | 30 |
| `-w` | 網頁版的 port | 9528 |
| `-a` | 對電腦時 bot 每步的間隔（毫秒；攻擊後再多停 1 秒） | 1000 |
| `-b` | 只聽這個位址（預設全部介面） | — |

都可以設成 0 關掉。`nc` 不會自己送 `PING`，手動測試時用 `-t 0`，不然 10 秒後會被斷線；也可以加 `-T 0` 不限時。

## Client

圖形版是 `bin/client_gui`，文字版是 `bin/client`，參數相同：

```bash
./bin/client_gui -n Alice             # 圖形介面
./bin/client -n Alice                 # 文字模式，輸入 help 看指令
```

一個人測試時，開一個自己玩的 client，再開一個 bot 當對手：

```bash
./bin/client_gui -n Me -c             # 自動開房（房號會顯示在畫面上）
./bin/client -n Bot -j 1 -b -d 500    # bot 加入房間 1，每步間隔 0.5 秒
```

圖形版是 3D 斜視角（raylib 正交相機），←／→ 旋轉視角，席位 1 開局會自動轉 180° 讓自己的隊伍在左邊。操作：點自己的隊員啟動，在下方動作列選要做什麼（或按 1–4），再點綠色格子或有框的目標；按 E 或「結束行動」結束這名隊員的行動。

### 編 raylib

raylib 只用來畫圖，網路與 thread 都是自己用 C 寫的（專題規定）。raylib 不進 git，每台機器要自己編一次，放在 `third_party/raylib-src`，`make` 偵測到就會順便編出 `bin/client_gui`。

有 sudo 的機器（例如自己的 WSL）：

```bash
sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev
```

```bash
git clone --depth 1 --branch 5.5 https://github.com/raysan5/raylib.git third_party/raylib-src
```

```bash
make -C third_party/raylib-src/src PLATFORM=PLATFORM_DESKTOP RAYLIB_LIBTYPE=STATIC
```

沒有 sudo 的機器：用 `apt-get download` 把上面那些 -dev 套件抓下來，用 `dpkg-deb -x` 解到 `third_party/sysroot`，編 raylib 時加上 `CUSTOM_CFLAGS="-I$PWD/third_party/sysroot/usr/include"`；再建 `third_party/lib/libGL.so`、`libX11.so` 兩個連結，指到系統的 `libGL.so.1`、`libX11.so.6`。

中文字型預設用 `DroidSansFallbackFull.ttf`，英數字用 DejaVu Sans；找不到中文字型時用 `-f` 指定一個 `.ttf`（raylib 不支援 `.ttc`），WSL 可以用 `/mnt/c/Windows/Fonts/kaiu.ttf`。

## 網頁版

同一個 server 也提供網頁版：瀏覽器打開 `http://主機:9528/` 就能玩，網頁用 WebSocket 連回 server，跟 TCP 版的 client 可以互打。網路的部分（WebSocket 握手、frame、SHA-1、base64）都是 server 裡自己用 C 寫的（`server/ws.c`）；client 是同一份程式碼用 Emscripten 編成 WebAssembly，只把連線層換成 `client/conn_web.c`。

網址參數：`?name=暱稱`、`?ai=1`（直接開一局對電腦）、`?create=1`、`?join=房號`、`?bot=1`（交給 bot 下）、`?delay=毫秒`。

### 部署在這台機器（自己的裝置用瀏覽器玩）

```bash
scripts/deploy_web.sh start
```

server 只聽 Tailscale 的位址。改完程式用 `scripts/deploy_web.sh restart` 重新編譯、重啟，瀏覽器重新整理就是新版本；`stop` 停掉、`status` 看狀態，log 在 `build/deploy/server.log`。

### 編網頁版

```bash
git clone https://github.com/emscripten-core/emsdk.git ~/emsdk
```

```bash
cd ~/emsdk && ./emsdk install 3.1.73 && ./emsdk activate 3.1.73
```

raylib 要另外編一份網頁版。raylib 5.5 網頁版的輸出檔名也是 `libraylib.a`，會蓋掉桌面版，所以編完改名，再把桌面版編回來：

```bash
source ~/emsdk/emsdk_env.sh && make -C third_party/raylib-src/src PLATFORM=PLATFORM_WEB -B && mv third_party/raylib-src/src/libraylib.a third_party/raylib-src/src/libraylib.web.a
```

```bash
source ~/emsdk/emsdk_env.sh && make web
```

輸出在 `web/`（`warchess.js`、`.wasm`、`.data`，不進 git）。

## 遊戲規則

每席突擊兵、狙擊手、醫療兵、偵察兵各一，在 11 × 7 的地圖上爭奪 3 個據點，5 回合後比分數。職業數值、技能、地形、擲骰規則見 [docs/design.md](docs/design.md) 的「遊戲規則」。

文字版的指令輸入 `help` 查；圖形版先在下方動作列選「移動／射擊／近戰／技能」（或按 1–4），再點目標，紅框上的百分比是命中率（已算進掩體與標記）。

## 協定上補充的細節

設計文件沒寫、實作時定下來的：

- 加入房間的人也會收到一則 `PLAYER_JOINED <房主名字>`，才知道對手是誰
- 對局中有人離開或斷線，另一方先收到 `PLAYER_LEFT`，再收到 `GAME_OVER`
- 一行超過 512 bytes：回 `ERR PARSE line_too_long` 後斷線
- 所有 socket 都開 `TCP_NODELAY`，不然小訊息每則可能多等幾十 ms
