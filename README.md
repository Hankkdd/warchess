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
make          # 產生 bin/server、bin/client
make test     # 單元測試（500 場模擬對戰）＋整合測試（啟動 server，20 場網路對戰與驗收情境）
make asan     # 開 AddressSanitizer／UBSan 跑測試
make tsan     # 開 ThreadSanitizer 檢查 server 的 race condition
make RAYLIB=1 # client 連 raylib（需要先裝好）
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

```bash
./bin/client -n Alice                 # 文字模式，輸入 help 看指令
./bin/client -n Bob -j 1 -b           # 加入房間 1，bot 自動下
```

一個人測試時，可以開一個自己玩的 client，再開一個 bot 當對手：

```bash
./bin/client -n Me -c                 # 自動開房（房號會顯示在狀態列）
./bin/client -n Bot -j 1 -b -d 500    # bot 加入，每步間隔 0.5 秒
```

圖形介面要先有 raylib，再用 `make RAYLIB=1` 編譯。raylib 裝在系統裡就會自動找到；如果是自己編的，用 `RAYLIB_DIR=…/raylib/src` 指過去。中文字型預設用 `DroidSansFallbackFull.ttf`，找不到就用 `-f` 指定一個 `.ttf`（raylib 不支援 `.ttc`）。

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
