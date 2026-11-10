# 戰棋 (warchess)

1v1 線上小隊戰術遊戲。設計見 [docs/design.md](docs/design.md)。

## 目錄

| 路徑 | 內容 | 負責 |
| --- | --- | --- |
| `common/` | `game.h`／`game.c` 規則模組、`protocol.h`／`protocol.c` 協定解析 | B（協定工具 A 也會用） |
| `server/` | `match.c` 對局狀態機與擲骰（不碰網路）；`main.c` 連線、大廳、房間 | A + B |
| `client/` | 網路 thread、本地狀態、畫面 | C |
| `tests/` | 不需要網路的單元測試 | B |

## PoC 規則

- 距離只算上下左右；每次啟動 2 點行動點，移動 1 格或射擊 1 次各花 1 點，用完自動結束
- 射擊不看視線，擲 d20 ≥ 門檻就命中，門檻隨距離變高；數值在 `common/game.c` 的 `UNIT_STATS`
- 啟動結束後換對方，對方沒有可啟動的隊員就同一方繼續；雙方都動完就回合結算，每回合席位 0 先手
- 分數暫時是擊殺數；一方全滅或打滿 5 回合結束，同分算平手（`GAME_OVER` 的勝方是 `-1`）
| `maps/` | 地圖檔，server 和 client 都讀 | 共用 |

## 編譯與執行

都在專案根目錄下執行（程式用相對路徑讀 `maps/`）。

```bash
make          # 產生 bin/server、bin/client
make test     # 跑單元測試（含 500 場不靠網路的模擬對戰）
make asan     # 開 AddressSanitizer／UBSan 跑測試
make RAYLIB=1 # client 連 raylib（需要先裝好）
```

```bash
./bin/server 9527
nc 127.0.0.1 9527   # 手動測試
```
