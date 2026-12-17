#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""打开一场 match 里的 round 页面，看有没有回合日志可下。"""
import html
import re
import urllib.request

BASE = "http://192.168.180.56:18082"
UA = {"User-Agent": "Mozilla/5.0"}


def fetch(path):
    return urllib.request.urlopen(urllib.request.Request(BASE + path, headers=UA), timeout=20).read().decode("utf-8", "replace")


def clean(s):
    return html.unescape(re.sub(r"<[^>]+>", "", s)).strip()


def main():
    mid = "6b23f7d5e4c68d6cafaaf425"
    body = fetch("/match/" + mid)
    rounds = re.findall(r'href="(/match/[0-9a-f]+/round/[0-9a-f]+)"', body)
    print("rounds:", rounds)
    if not rounds:
        return
    rb = fetch(rounds[0])
    print("round page len", len(rb))
    for kw in ("download", "log", "Log", "replay", "导出", "日志"):
        print(" ", kw, rb.count(kw))
    links = re.findall(r'href="([^"]+)"', rb)
    from collections import Counter
    print(Counter(re.sub(r"[0-9a-f]{16,}", "<id>", u) for u in links).most_common(20))
    print("--- text ---")
    print(clean(rb)[:800])
    print("--- search download in html ---")
    for m in re.finditer(r'download', rb):
        print(rb[max(0, m.start() - 120):m.start() + 160].replace("\n", " ")[:280])


if __name__ == "__main__":
    main()
