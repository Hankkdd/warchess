# 期末 demo 步驟

規定：至少兩台機器連線（只在一台上跑會打 7 折）；教室 WiFi 是 LAN，連不到外網。

## 出發前（在開發機上）

```bash
source ~/emsdk/emsdk_env.sh
make dist
```

產生 `build/warchess-demo.tar.gz`，複製到 USB 或筆電。裡面是已 commit 的原始碼加上編好的網頁版（`web/warchess.*`），不需要網路也不需要 emsdk。

## 教室：server 那台

```bash
tar xzf warchess-demo.tar.gz
cd warchess
make
./bin/server
```

`make` 只需要 gcc，沒有 raylib 時會編出 `bin/server` 和文字版 `bin/client`。server 要在 `warchess/` 目錄下執行，才讀得到 `maps/` 和 `web/`。

查這台的 IP（記下 LAN 那張網卡的位址，例如 `192.168.x.x`）：

```bash
ip -4 addr
```

## 教室：其他機器

網頁版（任何有瀏覽器的機器，手機也行）：

```
http://<server IP>:9528/?name=Alice
```

文字版（另一台也解壓並 `make` 過）：

```bash
./bin/client -n Bob <server IP> 9527
```

## 連不上時

| 現象 | 檢查 |
| --- | --- |
| 瀏覽器一直轉圈或連線被拒 | server 那台的防火牆擋了 9527／9528；Ubuntu 用 `sudo ufw status` 看 |
| 本機 `127.0.0.1` 可以、別台不行 | 兩台不在同一個網段，或筆電連到別的 WiFi |
| 網頁打開是 404 | server 不是在 `warchess/` 目錄下啟動的 |
| VM 裡跑 server | 網卡要設成橋接模式；WSL 要在 `.wslconfig` 設 `networkingMode=mirrored` |

## 建議的 demo 順序

1. 兩台各開一個 client，一邊開房、一邊用房號加入，打幾步。
2. 拔掉其中一台的連線（關分頁或 Ctrl+C），對手收到斷線通知；在保留時間內重連回到同一局。
3. 第三台開另一間房對電腦，展示多間房同時進行。
4. 文字版按 Ctrl+D 正常離開。
