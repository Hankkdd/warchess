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

`-t` 是心跳逾時秒數，預設 10 秒。`nc` 不會自己送 `PING`，手動測試時用 `-t 0` 關掉，不然 10 秒後會被斷線。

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

圖形版操作：點自己的隊員啟動，點綠色格子移動，點紅框的敵人射擊（框上的百分比是命中率），按 E 或「結束行動」結束這名隊員的行動。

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

## PoC 規則

- 距離只算上下左右；每次啟動 2 點行動點，移動 1 格或射擊 1 次各花 1 點，用完自動結束
- 射擊不看視線，擲 d20 ≥ 門檻就命中，門檻隨距離變高；數值在 `common/game.c` 的 `UNIT_STATS`
- 啟動結束後換對方，對方沒有可啟動的隊員就同一方繼續；雙方都動完就回合結算，每回合席位 0 先手
- 分數暫時是擊殺數；一方全滅或打滿 5 回合結束，同分算平手（`GAME_OVER` 的勝方是 `-1`）

## 協定上補充的細節

設計文件沒寫、實作時定下來的：

- 加入房間的人也會收到一則 `PLAYER_JOINED <房主名字>`，才知道對手是誰
- 對局中有人離開或斷線，另一方先收到 `PLAYER_LEFT`，再收到 `GAME_OVER`
- 一行超過 512 bytes：回 `ERR PARSE line_too_long` 後斷線
- 所有 socket 都開 `TCP_NODELAY`，不然小訊息每則可能多等幾十 ms
