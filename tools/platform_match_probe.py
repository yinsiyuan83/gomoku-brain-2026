#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""看一场 match 页面里有什么（有没有回合日志可下）。"""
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
    sub = fetch("/submission/6b11861ddfaed100136c0537")
    rows = re.findall(r'<tr data-id="([0-9a-f]+)">(.*?)</tr>', sub, re.S)
    print("matches on page:", len(rows))
    done = [(mid, body) for mid, body in rows if "Pending" not in body.split("</a>")[0]]
    print("non-pending:", len(done))
    for mid, body in done[:6]:
        print(" ", mid, "|", clean(body)[:140].replace("\n", " "))
    if not done:
        return
    mid = done[0][0]
    body = fetch("/match/" + mid)
    print("match page len", len(body))
    for kw in ("round", "log", "download", "replay", "导出"):
        print(" ", kw, body.count(kw))
    links = re.findall(r'href="([^"]+)"', body)
    from collections import Counter
    print(Counter(re.sub(r"[0-9a-f]{16,}", "<id>", u) for u in links).most_common(15))
    print(clean(body)[:1200])


if __name__ == "__main__":
    main()
