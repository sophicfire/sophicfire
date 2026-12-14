#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-1: the node book's appendix (docs/tutorials/book/<lang>/nodes-appendix.md), written from the node registry.

    python3 tools/tutorial_book/shots/node_index.py [--app PATH]

Every node kind an AI client or the library can find (nodes_kinds: private, hidden and paused kinds left out), by its
category, with the chapters whose graphs use it (the kinds in shoot.py's node chapter and shots/nodes_NN.py, plus a few
named only in the text, TEXT_ONLY below). Chinese names and categories come from translations/dnurbs_zh_CN.ts. A test
instance of its own is started for the registry (a scratch settings folder and socket, as shoot.py does).
"""
import argparse
import glob
import html
import os
import re
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import shoot  # noqa: E402

REPO = shoot.REPO
BOOK = os.path.join(REPO, "docs", "tutorials", "book")
TS = os.path.join(REPO, "translations", "dnurbs_zh_CN.ts")
# Kinds a chapter talks about without building them in a graph.
TEXT_ONLY = {"epw.read": [16], "solar.radiation": [16]}


def zh_names():
    text = open(TS, encoding="utf-8").read()
    out = {}
    for src, tr in re.findall(r"<source>(.*?)</source>\s*<translation[^>]*>(.*?)</translation>", text, re.S):
        if tr:
            out.setdefault(html.unescape(src), html.unescape(tr))
    return out


def chapters_of_kinds():
    """kind key -> chapters whose shot scripts build it."""
    used = {}
    files = [(1, os.path.join(os.path.dirname(HERE), "shoot.py"))]
    files += [(int(re.search(r"nodes_(\d+)\.py$", f).group(1)), f) for f in glob.glob(os.path.join(HERE, "nodes_[0-9][0-9].py"))]
    for ch, path in files:
        src = open(path, encoding="utf-8").read()
        if ch == 1:  # only the node chapter's part of shoot.py
            src = src[src.find("def shoot_nodes"):src.find("def main")]
        for k in re.findall(r"""(?:["']kind["']\s*:\s*|kind=)["']([^"']+)["']""", src):
            used.setdefault(k, set()).add(ch)
    for k, chs in TEXT_ONLY.items():
        used.setdefault(k, set()).update(chs)
    return used


def all_kinds(s):
    """Every kind nodes_kinds finds, gathered query by query (it answers at most 300 at a time)."""
    first = s.ask({"cmd": "nodes_kinds", "query": "", "limit": 300})
    total = first.get("found", 0)
    kinds = {k["key"]: k for k in first.get("kinds", [])}
    queries = set()
    for k in list(kinds.values()):
        queries.add(k["category"])
    tried = set()
    while len(kinds) < total:
        todo = [q for q in queries if q not in tried]
        if not todo:
            # the keys' first parts ("crv", "sf", "native:Environment/sun" ...) as words
            more = {re.split(r"[./]", k)[0] for k in kinds} | {w for k in kinds for w in re.split(r"[^A-Za-z]+", kinds[k]["name"]) if len(w) > 2}
            todo = [q for q in more if q not in tried]
            if not todo:
                break
        for q in todo:
            tried.add(q)
            r = s.ask({"cmd": "nodes_kinds", "query": q, "limit": 300})
            for k in r.get("kinds", []):
                if k["key"] not in kinds:
                    kinds[k["key"]] = k
                    queries.add(k["category"])
            if len(kinds) >= total:
                break
    print("kinds: %d of %d" % (len(kinds), total))
    return list(kinds.values())


def short_key(key):
    return key.split("/", 1)[1] if key.startswith("native:") and "/" in key else key


def index_md(kinds, used, lang, zh):
    by_cat = {}
    for k in kinds:
        by_cat.setdefault(k["category"], []).append(k)
    lines = []
    for cat in sorted(by_cat, key=lambda c: c.lower()):
        title = zh.get(cat, cat) if lang == "zh" else cat
        lines.append("### %s%s" % (title, " (%s)" % cat if lang == "zh" and title != cat else ""))
        lines.append("")
        for k in sorted(by_cat[cat], key=lambda k: k["name"].lower()):
            chs = sorted(used.get(k["key"], set()) | used.get(short_key(k["key"]), set()))
            name = k["name"]
            if lang == "zh" and zh.get(name, name) != name:
                name = "%s %s" % (zh[name], name)
            where = ""
            if chs:
                where = (" · 第 %s 章" % "、".join(str(c) for c in chs)) if lang == "zh" else (" · ch. %s" % ", ".join(str(c) for c in chs))
            lines.append("- **%s** `%s`%s" % (name, k["key"], where))
        lines.append("")
    return lines


HEAD = {
    "zh": """---
book: Sophicfire 节点教程
chapter: 附录
title: 节点索引、资源
kicker: 每种节点在哪一类、哪一章用到；书外还能去哪里学
---

::lead
这份索引由程序从 Sophicfire 的节点注册表生成，列出节点库和 AI 客户端能找到的每一种节点（共 {n} 种，分 {c} 类），按类排列；后面的“第几章”是本书哪几章的图用到了它。没有章号的节点，本书没有专门讲，但用法和同类节点相通：放下它，把鼠标停在端口上，或者点设置里的“这个节点的帮助”。
::

## 资源

::step
**节点编辑器里**

- **这个节点的帮助**：选中节点，设置面板里的这个按钮打开它的说明：每个输入输出是什么，配一个能跑的小例子。
- **节点示例**：“模板”菜单最后一项（第 15 章），按类排好的小图，每张都有注释框。
- **按键**：工具栏上的这个按钮列出线的颜色和快捷键。
- **我的节点**：自己存的脚本节点和子网（第 14、15 章），在用户节点文件夹里，“节点包…”窗口能打开它。
::

::step
**给 AI 客户端**

- `nodes_kinds query="..."`：按词找节点种类，回答里有输入输出；
- `describe_node kind=...`：一种节点的完整说明和例子；
- `nodes op=explain`、`problems`、`data`、`profile`：读图、查错、看数据、看用时（第 17 章）。
::

::step
**书外**

- 本系列的另一本书《Sophicfire 教程》讲建模命令：曲线、曲面、实体、切割和出图。节点图里的很多节点和那里的命令同名，做的事也一样。
- 环境分析用到的公开资料（第 16 章）：EPW 是 EnergyPlus 使用的逐时气象文件格式，各地的 EPW 文件可以从 EnergyPlus 网站和各国气象数据机构获得；太阳位置的公式来自美国 NOAA 公布的太阳位置计算方法。
::

## 节点索引

""",
    "en": """---
book: Sophicfire Nodes
chapter: Appendix
title: Node index and resources
kicker: Every node's category and the chapters that use it; where to learn more
---

::lead
This index is generated from Sophicfire's node registry. It lists every node kind the node library and AI clients can find ({n} kinds in {c} categories), by category; the chapter numbers after a node are the chapters of this book whose graphs use it. A node without a chapter number is not covered in this book, but it works like the others in its category: place it, rest the pointer on its ports, or click Help on This Node in its settings.
::

## Resources

::step
**In the node editor**

- **Help on This Node**: select a node and this button in its settings opens its guide: what each input and output is, with a small example that runs.
- **Node Examples**: the last item of the Templates menu (chapter 15), small graphs by category, each with comment frames.
- **Keys**: this toolbar button lists the wire colours and the shortcuts.
- **My Nodes**: your saved script nodes and subnets (chapters 14 and 15), in the user nodes folder, which the Node Packs… window opens.
::

::step
**For AI clients**

- `nodes_kinds query="..."`: finds node kinds by words, with their inputs and outputs;
- `describe_node kind=...`: one kind's full guide and example;
- `nodes op=explain`, `problems`, `data`, `profile`: reading a graph, finding errors, reading values, timing (chapter 17).
::

::step
**Beyond this book**

- The other book in this series, the Sophicfire tutorial, covers the modelling commands: curves, surfaces, solids, cutting and drawings. Many nodes share a name with a command there and do the same thing.
- The published sources behind the environmental analysis (chapter 16): EPW is the hourly weather file format used by EnergyPlus, and EPW files for places around the world are available from the EnergyPlus website and national weather data services; the sun position follows the solar position method published by the US NOAA.
::

## Node index

""",
}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--app", default=shoot.evallib.default_app())
    a = ap.parse_args()
    zh = zh_names()
    used = chapters_of_kinds()
    scratch = tempfile.mkdtemp(prefix="sf58d1_index_")
    with shoot.Shooter(a.app, "en", scratch) as s:
        kinds = all_kinds(s)
    cats = {k["category"] for k in kinds}
    for lang in ("zh", "en"):
        text = HEAD[lang].replace("{n}", str(len(kinds))).replace("{c}", str(len(cats)))
        text += "\n".join(index_md(kinds, used, lang, zh)) + "\n"
        with open(os.path.join(BOOK, lang, "nodes-appendix.md"), "w", encoding="utf-8") as f:
            f.write(text)
    missing = sorted(k for k in used if k not in {x["key"] for x in kinds} and k not in {short_key(x["key"]) for x in kinds})
    if missing:
        print("used in the book but not found by nodes_kinds:", ", ".join(missing))


if __name__ == "__main__":
    main()
