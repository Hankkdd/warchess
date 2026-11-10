# 戰棋 (warchess)

1v1 線上小隊戰術遊戲。設計見 [docs/design.md](docs/design.md)。

## 目錄

| 路徑 | 內容 | 負責 |
| --- | --- | --- |
| `common/` | `game.h`／`game.c` 規則模組、`protocol.h`／`protocol.c` 協定解析 | B（協定工具 A 也會用） |
| `server/` | 連線、大廳、房間、對局狀態機 | A + B |
| `client/` | 網路 thread、本地狀態、畫面 | C |
| `tests/` | 不需要網路的單元測試 | B |
| `maps/` | 地圖檔，server 和 client 都讀 | 共用 |

## 編譯與執行

都在專案根目錄下執行（程式用相對路徑讀 `maps/`）。

```bash
make          # 產生 bin/server、bin/client
make test     # 跑單元測試
make RAYLIB=1 # client 連 raylib（需要先裝好）
```

```bash
./bin/server 9527
nc 127.0.0.1 9527   # 手動測試
```
