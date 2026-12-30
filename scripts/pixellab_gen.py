#!/usr/bin/env python3
"""用 PixelLab API 生成 8 方向的像素角色，存成 assets/sprites/<名稱>/<方向>.png。

只是產生美術素材的工具，跟遊戲程式無關。API token 從 ~/.config/pixellab/token 讀（不要放進 repo）。

用法（在專案根目錄）：
  python3 scripts/pixellab_gen.py <名稱> "<英文描述>" [--size 64] [--view "low top-down"] [--seed N]
  python3 scripts/pixellab_gen.py --balance

描述裡的衣服顏色請用 bright magenta：遊戲載入時會把洋紅色換成藍隊或紅隊的顏色。
"""
import argparse
import io
import json
import os
import sys
import time
import urllib.request
import zipfile

API = "https://api.pixellab.ai/v2"
DIRS = ["south", "south-east", "east", "north-east", "north", "north-west", "west", "south-west"]


def token():
    with open(os.path.expanduser("~/.config/pixellab/token")) as f:
        return f.read().strip()


def call(method, path, body=None):
    req = urllib.request.Request(API + path, method=method,
                                 data=json.dumps(body).encode() if body is not None else None,
                                 headers={"Authorization": "Bearer " + token(), "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=120) as r:
            return json.load(r)
    except urllib.error.HTTPError as e:
        sys.exit(f"{method} {path} 失敗：{e.code} {e.read().decode()[:500]}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("name", nargs="?")
    ap.add_argument("description", nargs="?")
    ap.add_argument("--size", type=int, default=64)
    ap.add_argument("--view", default="low top-down")
    ap.add_argument("--seed", type=int)
    ap.add_argument("--balance", action="store_true")
    ap.add_argument("--character", help="已經生成過的 character_id：不重新生成，只下載")
    ap.add_argument("--dwarf", action="store_true", help="矮人的身形：腿短、肩和臀很寬、頭大一點")
    ap.add_argument("--preset", help="內建的身形比例：default、chibi、cartoon、stylized、realistic_male、realistic_female、heroic")
    ap.add_argument("--body", help="自訂身形比例：頭,手長,腿長,肩寬,臀寬（倍數，例如 1.1,1.2,0.9,1.5,1.2）")
    a = ap.parse_args()
    if a.balance or not a.name:
        print(json.dumps(call("GET", "/balance")))
        return

    body = {"description": a.description, "image_size": {"width": a.size, "height": a.size}, "view": a.view,
            "outline": "single color black outline", "shading": "medium shading", "detail": "medium detail"}
    if a.seed is not None:
        body["seed"] = a.seed
    if a.body:
        h, arm, leg, sh, hip = (float(x) for x in a.body.split(","))
        body["proportions"] = {"type": "custom", "head_size": h, "arms_length": arm, "legs_length": leg,
                               "shoulder_width": sh, "hip_width": hip}
    if a.preset:
        body["proportions"] = {"type": "preset", "name": a.preset}
    if a.dwarf:
        body["proportions"] = {"type": "custom", "head_size": 1.3, "arms_length": 0.85, "legs_length": 0.55,
                               "shoulder_width": 1.6, "hip_width": 1.7}
    if a.character:
        cid = a.character  # 已經生成過，只重新下載
    else:
        r = call("POST", "/create-character-with-8-directions", body)
        job, cid = r["background_job_id"], r["character_id"]
        print("job", job, "character", cid, flush=True)
        for _ in range(120):
            time.sleep(3)
            j = call("GET", f"/background-jobs/{job}")
            if j["status"] in ("completed", "failed"):
                break
        if j["status"] != "completed":
            sys.exit("生成失敗：" + json.dumps(j)[:500])
    # 圖片網址不能直接下載，改用 API 的 ZIP 匯出；只取 8 張方向圖，檔名照固定的格式寫，不信任壓縮檔裡的路徑
    req = urllib.request.Request(f"{API}/characters/{cid}/zip", headers={"Authorization": "Bearer " + token()})
    with urllib.request.urlopen(req, timeout=120) as r:
        z = zipfile.ZipFile(io.BytesIO(r.read()))
    out = os.path.join("assets", "sprites", a.name)
    os.makedirs(out, exist_ok=True)
    names = {n.rsplit("/", 1)[-1]: n for n in z.namelist() if "/rotations/" in n}
    for d in DIRS:
        with open(os.path.join(out, d + ".png"), "wb") as f:
            f.write(z.read(names[d + ".png"]))
    with open(os.path.join(out, "source.json"), "w") as f:
        json.dump({"character_id": cid, "description": a.description, "size": a.size, "view": a.view,
                   "seed": a.seed, "proportions": body.get("proportions")}, f, ensure_ascii=False, indent=2)
    print("存到", out)


if __name__ == "__main__":
    main()
