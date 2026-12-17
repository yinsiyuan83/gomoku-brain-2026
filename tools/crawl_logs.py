#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""抓我们提交（Shane #9）的全部对局与回合日志。

输出：
    data/logs/<match_id>__<round_id>.jsonl
    data/matches.json            [{match, status, opponent, rounds:[...]}]

用法：
    python tools/crawl_logs.py status      # 只看分页/数量
    python tools/crawl_logs.py crawl       # 抓全部
"""
import html
import json
import os
import re
import sys
import time
import urllib.request

BASE = "http://192.168.180.56:18082"
UA = {"User-Agent": "Mozilla/5.0"}
SUB = "6b11861ddfaed100136c0537"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, "data")
LOGS = os.path.join(DATA, "logs")


def fetch(path):
    req = urllib.request.Request(BASE + path, headers=UA)
    for attempt in range(3):
        try:
            return urllib.request.urlopen(req, timeout=25).read().decode("utf-8", "replace")
        except Exception as e:
            if attempt == 2:
                raise
            time.sleep(1)


def clean(s):
    return html.unescape(re.sub(r"<[^>]+>", "", s)).strip()


def parse_submission_page(body):
    """返回 [(match_id, status, opponent)]，以及最大页码。"""
    pages = [int(x) for x in re.findall(r'/submission/[0-9a-f]+/(\d+)', body)]
    pmax = max(pages) if pages else 1
    rows = re.findall(r'<tr data-id="([0-9a-f]+)">(.*?)</tr>', body, re.S)
    out = []
    for mid, r in rows:
        st = re.search(r'match-status--text[^>]*>\s*([A-Za-z]+)', r)
        tds = re.findall(r'<td[^>]*>(.*?)</td>', r, re.S)
        cells = [clean(x) for x in tds]
        opponent = cells[3] if len(cells) > 3 else ""
        out.append((mid, st.group(1) if st else "?", opponent))
    return out, pmax


def main():
    os.makedirs(LOGS, exist_ok=True)
    body = fetch("/submission/" + SUB)
    rows, pmax = parse_submission_page(body)
    print("page1 rows", len(rows), "pmax", pmax)
    if len(sys.argv) > 1 and sys.argv[1] == "status":
        print(rows[:5])
        return

    allrows = list(rows)
    for p in range(2, pmax + 1):
        b = fetch("/submission/%s/%d" % (SUB, p))
        r, _ = parse_submission_page(b)
        allrows.extend(r)
    print("total rows", len(allrows))
    seen = {}
    for mid, st, opp in allrows:
        seen[mid] = (st, opp)
    print("unique matches", len(seen))
    from collections import Counter
    print("status counts:", Counter(v[0] for v in seen.values()))
    with open(os.path.join(DATA, "matches.json"), "w", encoding="utf-8") as f:
        json.dump([{"match": k, "status": v[0], "opponent": v[1]} for k, v in seen.items()], f, ensure_ascii=False, indent=1)
    if len(sys.argv) > 1 and sys.argv[1] == "list":
        return
    limit = int(sys.argv[2]) if len(sys.argv) > 2 else 10**9

    nlogs = 0
    lose_ids = [k for k, v in seen.items() if v[0] == "Lose"][:limit]
    print("fetching logs for", len(lose_ids), "lose matches")
    for mid in lose_ids:
        rounds_path = os.path.join(LOGS, mid + ".rounds")
        if os.path.exists(rounds_path):
            rounds = json.load(open(rounds_path, encoding="utf-8"))
        else:
            mb = fetch("/match/" + mid)
            rounds = re.findall(r'href="(/match/[0-9a-f]+/round/[0-9a-f]+)"', mb)
            rounds = list(dict.fromkeys(rounds))
            json.dump(rounds, open(rounds_path, "w", encoding="utf-8"))
        for rp in rounds:
            rid = rp.rsplit("/", 1)[-1]
            fn = os.path.join(LOGS, rid + ".jsonl")
            if os.path.exists(fn):
                continue
            try:
                txt = fetch(rp + "/logs")
                open(fn, "w", encoding="utf-8").write(txt)
                nlogs += 1
            except Exception as e:
                print("ERR", rp, e)
    print("downloaded new logs:", nlogs)
    print("files:", len(os.listdir(LOGS)))


if __name__ == "__main__":
    main()
