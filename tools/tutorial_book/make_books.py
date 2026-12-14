#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The two tutorial books whole, in Chinese and English: a cover, a table of contents, every chapter (macOS).

    python3 tools/tutorial_book/make_books.py [--out build/tutorial_book] [--lang zh|en] [--book sophicfire|nodes] [--jobs 4]
    python3 tools/tutorial_book/make_books.py --release dist/<version>   # and copies for the GitHub Release
    python3 tools/tutorial_book/make_books.py --contents     # docs/tutorials/book/README.md only: the list on GitHub

The contents list every chapter and section with its page, each a link; the same list is in the PDF's bookmarks. Pages are
numbered through the book, the cover being page 1, so the printed number is the one the PDF reader shows.
build_book.py makes the web pages; cover.py the covers (made here when missing).
"""
import argparse
import concurrent.futures
import html
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_book as bb  # noqa: E402

NAMES = {("sophicfire", "zh"): "Sophicfire教程", ("nodes", "zh"): "节点教程",
         ("sophicfire", "en"): "Sophicfire教程", ("nodes", "en"): "节点教程"}   # file names: <name>_<lang>.pdf
PARTS = {"sophicfire": {1: ("第一部分　基础", "Part one · Basics"), 14: ("第二部分　Sophicfire 自己的工具", "Part two · Sophicfire's own tools")},
         "nodes": {}}
CSS = """<style>
@page{@bottom-center{content:none}}
.toc h1{font-family:var(--serif);font-size:34px;font-weight:600;margin:0 0 22px}
.toc a{color:inherit;text-decoration:none;display:flex;align-items:baseline;gap:8px}
.toc a i{flex:1;border-bottom:1px dotted #c4c8cc;transform:translateY(-3px)}
.toc .part{font-size:11px;letter-spacing:.12em;color:var(--red);margin:26px 0 8px;break-after:avoid}
.toc .ch{font-weight:600;font-size:14px;margin-top:11px;break-after:avoid;line-height:1.5}
.toc .ch b{color:var(--red);font-weight:600;min-width:1.7em}
.toc .se{font-size:11.5px;color:var(--ink-2);padding-left:2.2em;line-height:1.65;break-inside:avoid}
.toc .se b{font-weight:400;color:var(--ink-3);min-width:2.6em}
</style>"""


def chapters(book, lang):
    """The book's chapters in order: the foreword, the numbered ones, the appendix."""
    d, got = os.path.join(bb.BOOK, lang), []
    for f in sorted(os.listdir(d)):
        if f.endswith(".md") and f.startswith(book + "-"):
            head, body = bb.parse(os.path.join(d, f), lang)
            num = head["chapter"].strip()
            key = int(num) if num.isdigit() else (0 if "foreword" in f else 999)
            sections = [re.sub(r"<[^>]+>", "", re.sub(r'<span class="sec">.*?</span>', "", s))
                        for s in re.findall(r"<h2 id=\"s\d+\">(.*?)</h2>", body, re.S)]
            got.append({"name": f[:-3], "key": key, "num": num, "title": head["title"], "book": head["book"],
                        "head": head, "body": body, "sections": [html.unescape(s) for s in sections]})
    return sorted(got, key=lambda c: c["key"])


def contents_html(book, lang, chs, page_of):
    rows = []
    e = html.escape
    for ch in chs:
        if ch["key"] in PARTS[book]:
            rows.append('<div class="part">%s</div>' % e(PARTS[book][ch["key"]][lang == "en"]))
        p = page_of(ch, 0)
        num = "<b>%s</b>" % ch["num"] if ch["num"].isdigit() else ""
        head = ch["title"] if num else "%s%s%s" % (ch["num"], "　" if lang == "zh" else " · ", ch["title"])
        rows.append('<div class="ch"><a href="https://book.invalid/p/%d">%s<span>%s</span><i></i><span>%d</span></a></div>' % (p, num, e(head), p))
        for k, s in enumerate(ch["sections"], 1):
            p = page_of(ch, k)
            n = "<b>%s.%d</b>" % (ch["num"], k) if num else ""
            rows.append('<div class="se"><a href="https://book.invalid/p/%d">%s<span>%s</span><i></i><span>%d</span></a></div>' % (p, n, e(s), p))
    return ('<!DOCTYPE html><html lang="%s"><head><meta charset="utf-8"><link rel="stylesheet" href="../style/book.css">%s</head>'
            '<body><main class="toc"><h1>%s</h1>%s</main></body></html>'
            % ("zh-CN" if lang == "zh" else "en", CSS, "目录" if lang == "zh" else "Contents", "".join(rows)))


def print_pdf(exe, text, htm, pdf):
    with open(htm, "w", encoding="utf-8") as f:
        f.write(text)
    r = subprocess.run([exe, htm, pdf] + list(bb.PDF_MARGINS), capture_output=True, text=True)
    os.remove(htm)
    if r.returncode:
        raise SystemExit("PDF failed for %s: %s" % (pdf, r.stderr.strip()))
    return pdf


def make(book, lang, out, exe, join, jobs):
    chs, tmp = chapters(book, lang), os.path.join(out, "." + "whole")
    os.makedirs(tmp, exist_ok=True)
    at = lambda n: os.path.join(tmp, "%s_%s" % (lang, n))

    def one(ch):
        # Each section's heading carries a link only pdfjoin reads: it says on which page the section came to stand.
        body = re.sub(r'<h2 id="s(\d+)">(.*?)</h2>',
                      r'<h2 id="s\1"><a href="https://book.invalid/s/\1" style="color:inherit;text-decoration:none">\2</a></h2>',
                      ch["body"], flags=re.S)
        text = bb.page(ch["head"], body, lang, True).replace("</head>", "<style>@page{@bottom-center{content:none}}</style></head>", 1)
        return print_pdf(exe, text, os.path.join(out, lang, ".w-%s.html" % ch["name"]), at(ch["name"] + ".pdf"))

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        files = list(pool.map(one, chs))
    scan = [json.loads(l) for l in subprocess.run([join, "scan"] + files, check=True, capture_output=True, text=True).stdout.splitlines()]
    for ch, s in zip(chs, scan):
        if len(s["sections"]) != len(ch["sections"]):
            raise SystemExit("%s: %d of %d sections found in its PDF" % (ch["name"], len(s["sections"]), len(ch["sections"])))
    cover = os.path.join(out, "cover-%s_%s.pdf" % (book, lang))
    if not os.path.exists(cover):
        subprocess.run([sys.executable, os.path.join(HERE, "cover.py"), "--out", out], check=True)

    toc, n = at("contents-%s.pdf" % book), 4
    for _ in range(4):   # the contents' own length moves every page after it: again until it agrees
        starts, p = {}, 2 + n
        for ch, s in zip(chs, scan):
            starts[ch["name"]] = (p, s)
            p += s["pages"]
        page_of = lambda ch, k: starts[ch["name"]][0] + (starts[ch["name"]][1]["sections"][str(k)] if k else 0)
        print_pdf(exe, contents_html(book, lang, chs, page_of), os.path.join(out, lang, ".w-contents-%s.html" % book), toc)
        got = json.loads(subprocess.run([join, "scan", toc], check=True, capture_output=True, text=True).stdout)["pages"]
        if got == n:
            break
        n = got
    else:
        raise SystemExit("the contents' length does not settle")
    label = lambda ch: "%s  %s" % (ch["num"], ch["title"])
    spec = {"title": chs[0]["book"], "author": "Wendong Wang",
            "files": [{"path": cover, "number": False}, {"path": toc, "number": True}] + [{"path": f, "number": True} for f in files],
            "outline": [{"title": "目录" if lang == "zh" else "Contents", "page": 2}] +
                       [{"title": label(ch), "page": page_of(ch, 0),
                         "children": [{"title": s, "page": page_of(ch, k)} for k, s in enumerate(ch["sections"], 1)]} for ch in chs]}
    sp = at("spec-%s.json" % book)
    with open(sp, "w", encoding="utf-8") as f:
        json.dump(spec, f, ensure_ascii=False)
    pdf = os.path.join(out, "%s_%s.pdf" % (NAMES[(book, lang)], lang))
    said = subprocess.run([join, "join", sp, pdf], check=True, capture_output=True, text=True).stdout.strip()
    print("%s: %s, %.0f MB" % (pdf, said, os.path.getsize(pdf) / 1e6), flush=True)


def contents_md():
    """docs/tutorials/book/README.md: what GitHub shows for the folder."""
    at = "https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-%s-%s.pdf"
    pdfs = lambda lang: ", ".join("[%s (%s)](%s)" % (chapters(b, l)[0]["book"], l, at % ("Guide" if b == "sophicfire" else "Nodes", l))
                                  for l in ((lang,) + tuple(x for x in bb.LANGS if x != lang)) for b in ("sophicfire", "nodes"))
    o = ["<!-- Made by tools/tutorial_book/make_books.py --contents: do not edit by hand. -->", "# Sophicfire tutorials / Sophicfire 教程", "",
         "Two books, each in English and Chinese, to read as PDF: " + pdfs("en") + ". The `.md` files here are their sources, in a format of our own, so they "
         "do not read well on GitHub. To make the web pages: `python3 tools/tutorial_book/build_book.py --no-pdf` (then open "
         "`build/tutorial_book/index.html`); the PDFs, on a Mac: `python3 tools/tutorial_book/make_books.py`.", "",
         "两本书，中英文各一份，可以直接看 PDF：" + pdfs("zh") + "。这里的 `.md` 是源文件，用的是我们自己的格式，在 GitHub 上直接看不太好读。生成网页："
         "`python3 tools/tutorial_book/build_book.py --no-pdf`，然后打开 `build/tutorial_book/index.html`；生成 PDF（Mac 上）："
         "`python3 tools/tutorial_book/make_books.py`。", ""]
    for lang in ("en", "zh"):
        for book in ("sophicfire", "nodes"):
            chs = chapters(book, lang)
            o += ["## " + chs[0]["book"], ""]
            for ch in chs:
                if ch["key"] in PARTS[book]:
                    o += ["", "**%s**" % PARTS[book][ch["key"]][lang == "en"], ""]
                o.append("- %s [%s](%s/%s.md)" % (ch["num"] + ("." if ch["num"].isdigit() else ":"), ch["title"], lang, ch["name"]))
                if ch["sections"]:
                    o.append("  <br><sub>%s</sub>" % " · ".join(html.escape(s) for s in ch["sections"]))
            o.append("")
    with open(os.path.join(bb.BOOK, "README.md"), "w", encoding="utf-8") as f:
        f.write("\n".join(o))


def main():
    ap = argparse.ArgumentParser(description="Join the tutorial books: cover, contents, chapters.")
    ap.add_argument("--out", default=os.path.join(bb.REPO, "build", "tutorial_book"))
    ap.add_argument("--lang", choices=bb.LANGS)
    ap.add_argument("--book", choices=("sophicfire", "nodes"))
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--contents", action="store_true")
    ap.add_argument("--release", metavar="DIR", help="also copy the four books there under their release names")
    a = ap.parse_args()
    contents_md()
    if a.contents:
        return
    out = os.path.abspath(a.out)
    subprocess.run([sys.executable, os.path.join(HERE, "build_book.py"), "--out", out, "--no-pdf"], check=True, stdout=subprocess.DEVNULL)
    exe = bb.printer(out)
    join, src = os.path.join(out, "tool", "pdfjoin"), os.path.join(HERE, "pdfjoin.swift")
    if not os.path.exists(join) or os.path.getmtime(join) < os.path.getmtime(src):
        subprocess.run(["swiftc", "-O", src, "-o", join], check=True)
    for lang in bb.LANGS if not a.lang else (a.lang,):
        for book in ("sophicfire", "nodes") if not a.book else (a.book,):
            make(book, lang, out, exe, join, a.jobs)
            if a.release:
                os.makedirs(a.release, exist_ok=True)
                shutil.copyfile(os.path.join(out, "%s_%s.pdf" % (NAMES[(book, lang)], lang)),
                                os.path.join(a.release, "Sophicfire-%s-%s.pdf" % ("Guide" if book == "sophicfire" else "Nodes", lang)))


if __name__ == "__main__":
    main()
