#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""读评测平台（localhost 代理可达）的公开页面。

用法：
    python tools/platform.py scoreboard            # 全榜
    python tools/platform.py user                  # 我们的页面链接
    python tools/platform.py get <path>            # 抓某个公开页面
"""
import html
import re
import sys
import urllib.request

BASE = "http://192.168.180.56:18082"
UA = {"User-Agent": "Mozilla/5.0"}


def fetch(path="/"):
    req = urllib.request.Request(BASE + path, headers=UA)
    return urllib.request.urlopen(req, timeout=20).read().decode("utf-8", "replace")


def clean(s):
    return html.unescape(re.sub(r"<[^>]+>", "", s)).strip()


def parse_rows(body):
    m = re.search(r"<tbody>(.*?)</tbody>", body, re.S)
    if not m:
        return []
    out = []
    for r in re.findall(r"<tr[^>]*>(.*?)</tr>", m.group(1), re.S):
        tds = re.findall(r"<td[^>]*>(.*?)</td>", r, re.S)
        if len(tds) >= 2:
            out.append(([clean(x) for x in tds], re.findall(r'href="([^"]+)"', r)))
    return out


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "scoreboard"
    if cmd == "scoreboard":
        rows = parse_rows(fetch("/"))
        print("rows:", len(rows))
        for i, (cells, _) in enumerate(rows[:10]):
            print(i + 1, cells[:6])
        for i, (cells, _) in enumerate(rows):
            if cells[1].strip() == "Shane":
                print("OURS rank", i + 1, cells[:8])
    elif cmd == "user":
        rows = parse_rows(fetch("/"))
        for cells, hrefs in rows:
            if cells[1].strip() == "Shane":
                print("cells:", cells[:8])
                print("hrefs:", hrefs)
    elif cmd == "get":
        body = fetch(sys.argv[2])
        print("len", len(body))
        print(body[:3000])


if __name__ == "__main__":
    main()
