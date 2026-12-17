#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""探查平台提交页：列出对局表 + 链接，找有没有「回合日志」入口。"""
import html
import re
import sys
import urllib.request

BASE = "http://192.168.180.56:18082"
UA = {"User-Agent": "Mozilla/5.0"}


def fetch(path):
    return urllib.request.urlopen(urllib.request.Request(BASE + path, headers=UA), timeout=20).read().decode("utf-8", "replace")


def clean(s):
    return html.unescape(re.sub(r"<[^>]+>", "", s)).strip()


def main():
    body = fetch(sys.argv[1] if len(sys.argv) > 1 else "/submission/6b11861ddfaed100136c0537")
    print("len", len(body))
    # all links containing /round or /submission or /download
    links = re.findall(r'href="([^"]+)"', body)
    from collections import Counter
    print("link patterns:", Counter(re.sub(r"[0-9a-f]{16,}", "<id>", u) for u in links).most_common(20))
    for kw in ("round", "download", "log", "对局", "回合", "日志", "downloadRoundLog", "replay"):
        print(kw, body.count(kw))
    i = body.find("tbody")
    print("tbody at", i)
    if i > 0:
        print(body[i - 200:i + 2500])
    # sample text cells
    txt = clean(body)
    print("--- text sample ---")
    print(txt[:1500])


if __name__ == "__main__":
    main()
