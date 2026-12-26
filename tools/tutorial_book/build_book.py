#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58B (docs/commands/batch58_plan.md): the Sophicfire tutorials built from their sources into web pages and PDFs.

    python3 tools/tutorial_book/build_book.py [--out build/tutorial_book] [--no-pdf] [--only NAME]

Sources: docs/tutorials/book/<lang>/<name>.md (zh and en, the same names), pictures in docs/tutorials/book/img/, one
style sheet docs/tutorials/book/style/book.css for both books and both languages. Output: <out>/<lang>/<name>.html (the
web page; it uses <out>/img and <out>/style, copied there) and <out>/<lang>/<name>.pdf (A4, typeset from the same page by
Qt WebEngine: tools/tutorial_book/html2pdf, built into <out>/tool on first use; nothing is downloaded). <out>/index.html
lists them.

The pictures come from tools/tutorial_book/shoot.py (screenshots of Sophicfire itself) and diagrams.py (the diagrams).

The source format: Markdown-like text with a few blocks of our own.

    ---                                  the chapter's head
    book: Sophicfire 节点教程
    chapter: 1
    title: 认识界面和节点
    kicker: Hello nodes
    ---
    ::lead          ...  ::             the opening paragraph
    ::learn LABEL   - item ...  ::      what the chapter teaches
    ## Section title                     a section, numbered <chapter>.<n>; every section starts a page in the PDF
    ::hero IMG [frame]   caption  ::     the section's large result picture
    ::fig IMG [frame]    caption  ::     a full-width picture
    ::step [IMG [frame]]  text  ::       one step: picture left, words right; numbered 01, 02 ... in the section
    ::pair / ::grid4   IMG | caption ...  ::   pictures side by side (two, or four to a row)
    ::tip LABEL / ::ai LABEL / ::recap LABEL   text  ::   boxes
    mark X,Y,R N        (inside hero, fig, step) a red ring at X,Y (picture pixels), radius R, numbered N
    `code`  **strong**  [[key]] (the Mac's: Cmd and Option get the Windows keys in brackets)  ((N)) a mark's number in the text;  ``` fenced lines ```;  - list items

IMG is a path under docs/tutorials/book/img/; {lang} in it becomes zh or en. "frame" gives a window picture a hairline; "natural" shows a small
picture (one node) at 0.7 of its pixels, centred, instead of the column's width; "natural=0.4" picks another share (a tall panel).
"""
import argparse
import html
import os
import re
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
BOOK = os.path.join(REPO, "docs", "tutorials", "book")
LANGS = ("zh", "en")
PDF_MARGINS = ("20", "22", "22", "22")  # top right bottom left, mm
# How wide each kind of picture is shown (CSS px on the page), so a mark's number is the same size on every picture.
SHOWN = {"hero": 780, "fig": 780, "step": 440}
BADGE_PX = 10.5


# ------------------------------------------------------------------------------------------- pictures
def picture_size(path):
    with open(path, "rb") as f:
        head = f.read(4096)
    if head[:8] == b"\x89PNG\r\n\x1a\n":
        return struct.unpack(">II", head[16:24])
    if head[:3] == b"\xff\xd8\xff":  # a JPEG (photo-like pictures): the size is in its frame header
        with open(path, "rb") as f:
            data = f.read()
        at = 2
        while at + 9 < len(data) and data[at] == 0xFF:
            if data[at + 1] in (0xC0, 0xC1, 0xC2):
                return struct.unpack(">HH", data[at + 5:at + 9])[::-1]
            at += 2 + struct.unpack(">H", data[at + 2:at + 4])[0]
    m = re.search(rb'viewBox="\s*[-\d.]+\s+[-\d.]+\s+([\d.]+)\s+([\d.]+)', head)
    if m:
        return float(m.group(1)), float(m.group(2))
    raise SystemExit("Cannot read the size of %s" % path)


def figure(kind, img, flags, caption_html, marks, lang):
    rel = img.replace("{lang}", lang)
    src = os.path.join(BOOK, "img", rel)
    if not os.path.exists(src):
        raise SystemExit("Missing picture img/%s" % rel)
    w, h = picture_size(src)
    # a small picture (one node): shown at 0.7 of its pixels (or natural=F), not stretched to the column
    share = next((float(f.split("=", 1)[1]) for f in flags if f.startswith("natural=")), 0.7)
    natural = any(f == "natural" or f.startswith("natural=") for f in flags)
    cls = [c for c in (kind if kind in ("hero", "wide") else "", "frame" if "frame" in flags else "", "natural" if natural else "") if c]
    out = ['<figure class="%s"%s>' % (" ".join(cls),  ' style="--natural:%dpx"' % round(w * share) if natural else "")]
    out.append('<div class="shot"><img src="../img/%s" width="%d" height="%d" alt="">' % (html.escape(rel), w, h))
    if marks:
        shown = SHOWN.get(kind if kind != "wide" else "fig", 600)
        if natural:
            shown = min(shown, w * share)
        r_badge = w * BADGE_PX / shown
        out.append('<svg class="marks" viewBox="0 0 %d %d" preserveAspectRatio="none">' % (w, h))
        for (x, y, r, n) in marks:
            bx, by = x + r * 0.72, y - r * 0.72
            out.append('<circle class="ring" cx="%g" cy="%g" r="%g"/>' % (x, y, r))
            out.append('<circle class="badge" cx="%g" cy="%g" r="%g"/>' % (bx, by, r_badge))
            out.append('<text class="badge-n" x="%g" y="%g" font-size="%g">%s</text>' % (bx, by + r_badge * 0.05, r_badge * 1.25, html.escape(n)))
        out.append("</svg>")
    out.append("</div>")
    if caption_html:
        out.append("<figcaption>%s</figcaption>" % caption_html)
    out.append("</figure>")
    return "".join(out)


# ------------------------------------------------------------------------------------------- text
LANG = "zh"  # the page being read (parse sets it)
WINDOWS_KEYS = {"Cmd": "Ctrl", "Option": "Alt"}


def keys(m):
    """[[Cmd]]+[[Z]] is written with the Mac's keys; where Windows has others, they follow in brackets: Cmd+Z (Ctrl+Z)."""
    names = re.findall(r"\[\[([^\]]+)\]\]", m.group(0))
    show = lambda ks: "+".join("<kbd>%s</kbd>" % k for k in ks)
    here = [WINDOWS_KEYS.get(k, k) for k in names]
    if here == names:
        return show(names)
    before = m.string[:m.start()]
    if before.count("（") > before.count("）") or before.count("(") > before.count(")"):  # brackets already open
        return show(names) + ("，Windows 上是 " if LANG == "zh" else ", on Windows ") + show(here)
    return show(names) + ("（%s）" if LANG == "zh" else " (%s)") % show(here)


def inline(s):
    s = html.escape(s, quote=False)
    s = re.sub(r"`([^`]+)`", lambda m: "<code>%s</code>" % m.group(1), s)
    s = re.sub(r"\*\*([^*]+)\*\*", r"<strong>\1</strong>", s)
    s = re.sub(r"\[\[[^\]]+\]\](?:\+\[\[[^\]]+\]\])*", keys, s)
    s = s.replace("</kbd>） ", "</kbd>）")  # a full-width bracket carries its own room
    s = re.sub(r"\(\((\w{1,2})\)\)", r'<span class="mk">\1</span>', s)
    return s


def prose(lines):
    """Paragraphs, lists and fenced lines."""
    out, para, items, code = [], [], [], None

    def flush():
        nonlocal para, items
        if para:
            out.append("<p>%s</p>" % inline(" ".join(para) if not any(re.search(r"[一-鿿]$", p) for p in para) else "".join(para)))
            para = []
        if items:
            out.append('<ul class="plain">%s</ul>' % "".join("<li>%s</li>" % inline(i) for i in items))
            items = []

    for raw in lines:
        line = raw.rstrip()
        if code is not None:
            if line.strip() == "```":
                out.append("<pre>%s</pre>" % html.escape("\n".join(code)))
                code = None
            else:
                code.append(line)
            continue
        if line.strip() == "```":
            flush()
            code = []
        elif not line.strip():
            flush()
        elif line.lstrip().startswith("- "):
            if para:
                flush()
            items.append(line.lstrip()[2:])
        else:
            if items:
                flush()
            para.append(line.strip())
    flush()
    return "\n".join(out)


def split_marks(lines):
    marks, rest = [], []
    for line in lines:
        m = re.match(r"\s*mark\s+([\d.]+),([\d.]+),([\d.]+)\s+(\w+)\s*$", line)
        if m:
            marks.append((float(m.group(1)), float(m.group(2)), float(m.group(3)), m.group(4)))
        else:
            rest.append(line)
    return marks, rest


# ------------------------------------------------------------------------------------------- a chapter
def parse(path, lang):
    global LANG
    LANG = lang
    text = open(path, encoding="utf-8").read()
    m = re.match(r"---\n(.*?)\n---\n", text, re.S)
    if not m:
        raise SystemExit("%s: no head (--- ... ---)" % path)
    head = dict(re.match(r"(\w+):\s*(.*)", l).groups() for l in m.group(1).splitlines() if l.strip())
    body = text[m.end():].splitlines()
    chapter = head.get("chapter", "")
    parts, i, section, step = [], 0, 0, 0
    while i < len(body):
        line = body[i]
        if line.startswith("## "):
            section += 1
            step = 0
            sid = "s%d" % section
            num = '<span class="sec">%s.%d</span>' % (chapter, section) if chapter.strip().isdigit() else ""   # unnumbered parts: plain headings
            parts.append('<h2 id="%s">%s%s</h2>' % (sid, num, inline(line[3:].strip())))
            i += 1
            continue
        if line.startswith("### "):
            parts.append("<h3>%s</h3>" % inline(line[4:].strip()))
            i += 1
            continue
        if line.startswith("::") and line.strip() != "::":
            words = line[2:].split()
            kind, args = words[0], words[1:]
            j = i + 1
            block = []
            fence = False
            while j < len(body) and (fence or body[j].strip() != "::"):
                if body[j].strip() == "```":
                    fence = not fence
                block.append(body[j])
                j += 1
            i = j + 1
            if kind == "lead":
                parts.append('<p class="lead">%s</p>' % inline(" ".join(l.strip() for l in block if l.strip()) if lang == "en" else "".join(l.strip() for l in block)))
            elif kind == "learn":
                items = [l.strip()[2:] for l in block if l.strip().startswith("- ")]
                parts.append('<div class="learn"><span class="label">%s</span><ul>%s</ul></div>'
                             % (inline(" ".join(args)), "".join("<li>%s</li>" % inline(t) for t in items)))
            elif kind in ("hero", "fig"):
                marks, rest = split_marks(block)
                cap = prose(rest)
                cap = re.sub(r"^<p>(.*)</p>$", r"\1", cap, flags=re.S)
                parts.append(figure("hero" if kind == "hero" else "wide", args[0], args[1:], cap, marks, lang))
            elif kind == "step":
                step += 1
                marks, rest = split_marks(block)
                n = '<span class="n">%02d</span>' % step
                if args:
                    fig = figure("step", args[0], args[1:], "", marks, lang)
                    parts.append('<div class="step">%s<div class="text">%s%s</div></div>' % (fig, n, prose(rest)))
                else:
                    parts.append('<div class="step text-only"><div class="text">%s%s</div></div>' % (n, prose(rest)))
            elif kind in ("pair", "grid4"):
                figs = []
                for l in block:
                    if not l.strip():
                        continue
                    img, _, cap = l.partition("|")
                    imgw = img.split()
                    figs.append(figure("", imgw[0], imgw[1:], inline(cap.strip()), [], lang))
                parts.append('<div class="%s">%s</div>' % (kind, "".join(figs)))
            elif kind in ("tip", "ai", "recap"):
                cls = "recap" if kind == "recap" else "box " + kind
                parts.append('<div class="%s"><span class="label">%s</span>%s</div>' % (cls, inline(" ".join(args)), prose(block)))
            else:
                raise SystemExit("%s: unknown block ::%s" % (path, kind))
            continue
        # plain text up to the next block or heading
        j = i
        chunk = []
        fence = False
        while j < len(body) and (fence or not (body[j].startswith("##") or (body[j].startswith("::") and body[j].strip() != "::"))):
            if body[j].strip() == "```":
                fence = not fence
            chunk.append(body[j])
            j += 1
        parts.append(prose(chunk))
        i = j
    return head, "\n".join(p for p in parts if p)


def page(head, body, lang, for_pdf, nav=""):
    title = "%s · %s" % (head.get("title", ""), head.get("book", ""))
    running = ""
    if for_pdf:
        num = str(head.get("chapter", ""))
        if not num.strip().isdigit():   # an appendix or other unnumbered part: no "第 … 章" around it
            ch = ("%s　%s" if lang == "zh" else "%s · %s") % (num, head.get("title", ""))
        else:
            ch = ("第 %s 章　%s" if lang == "zh" else "Chapter %s · %s") % (num, head.get("title", ""))
        q = lambda s: s.replace("\\", "\\\\").replace('"', '\\"')
        running = ('<style>@page{@top-left{content:"%s";font-family:"Avenir Next","PingFang SC",sans-serif;font-size:7.5pt;color:#8a8f96;'
                   'letter-spacing:.06em}@top-right{content:"%s";font-family:"Avenir Next","PingFang SC",sans-serif;font-size:7.5pt;'
                   'color:#8a8f96}}@page:first{@top-left{content:none}@top-right{content:none}}</style>' % (q(head.get("book", "")), q(ch)))
    opener = ('<header class="opener"><div class="book">%s</div><div class="num">%s</div><h1>%s</h1>%s</header>'
              % (inline(head.get("book", "")), html.escape(head.get("chapter", "")), inline(head.get("title", "")),
                 '<div class="kicker">%s</div>' % inline(head["kicker"]) if head.get("kicker") else ""))
    foot = "Sophicfire · Copyright (c) 2026 Wendong Wang"
    return ('<!DOCTYPE html>\n<html lang="%s"><head><meta charset="utf-8">'
            '<meta name="viewport" content="width=device-width, initial-scale=1">'
            '<!-- Copyright (c) 2026 Wendong Wang -->\n<title>%s</title><link rel="stylesheet" href="../style/book.css">%s</head>\n'
            '<body>%s<main>%s\n%s\n</main>%s<footer>%s</footer></body></html>\n'
            % ("zh-CN" if lang == "zh" else "en", html.escape(title), running, nav, opener, body, nav, foot))


def order(name, head):
    """The book a chapter belongs to and its place in it: the foreword, the numbered chapters, the appendix."""
    num = head.get("chapter", "").strip()
    return (0 if name.startswith("sophicfire") else 1, int(num) if num.isdigit() else (0 if "foreword" in name else 999))


def nav_bar(lang, prev, nxt):
    """The web page's way round the book: the contents, the chapter before, the chapter after."""
    a = lambda c, s: '<a href="%s.html">%s</a>' % (c[0], s % html.escape(c[1].get("title", ""))) if c else "<span></span>"
    return ('<nav style="max-width:var(--measure);margin:0 auto;padding:18px 24px;display:flex;justify-content:space-between;gap:20px;'
            'font-size:13px">%s<a href="../index.html#%s">%s</a>%s</nav>'
            % (a(prev, "← %s"), lang, "目录" if lang == "zh" else "Contents", a(nxt, "%s →")))


# ------------------------------------------------------------------------------------------- the PDF printer
def printer(out):
    exe = os.path.join(out, "tool", "sophicfire_html2pdf")
    src = os.path.join(HERE, "html2pdf")
    newest = max(os.path.getmtime(os.path.join(src, f)) for f in os.listdir(src))
    if not os.path.exists(exe) or os.path.getmtime(exe) < newest:
        tool = os.path.join(out, "tool")
        prefix = "/opt/homebrew" if os.path.isdir("/opt/homebrew/lib/cmake/Qt6") else ""
        cfg = ["cmake", "-S", src, "-B", tool, "-DCMAKE_BUILD_TYPE=Release"] + (["-DCMAKE_PREFIX_PATH=" + prefix] if prefix else [])
        if shutil.which("ninja"):
            cfg += ["-G", "Ninja"]
        subprocess.run(cfg, check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["cmake", "--build", tool], check=True, stdout=subprocess.DEVNULL)
    return exe


def main():
    ap = argparse.ArgumentParser(description="Build the Sophicfire tutorials (HTML and PDF).")
    ap.add_argument("--out", default=os.path.join(REPO, "build", "tutorial_book"))
    ap.add_argument("--no-pdf", action="store_true")
    ap.add_argument("--only", help="one chapter's name (the file name without .md)")
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    for d in ("img", "style"):
        shutil.rmtree(os.path.join(out, d), ignore_errors=True)
        shutil.copytree(os.path.join(BOOK, d), os.path.join(out, d))
    made = []
    exe = None if a.no_pdf else printer(out)
    for lang in LANGS:
        os.makedirs(os.path.join(out, lang), exist_ok=True)
        found = [(n[:-3],) + parse(os.path.join(BOOK, lang, n), lang) for n in os.listdir(os.path.join(BOOK, lang)) if n.endswith(".md")]
        found.sort(key=lambda c: order(c[0], c[1]))
        for k, (name, head, body) in enumerate(found):
            if a.only and name != a.only:
                continue
            name += ".md"
            side = lambda i: found[i] if 0 <= i < len(found) and order(*found[i][:2])[0] == order(*found[k][:2])[0] else None
            htm = os.path.join(out, lang, name[:-3] + ".html")
            with open(htm, "w", encoding="utf-8") as f:
                f.write(page(head, body, lang, False, nav_bar(lang, side(k - 1), side(k + 1))))
            made.append((lang, head, htm, body))
            print(os.path.relpath(htm, REPO) if htm.startswith(REPO) else htm)
            if exe:
                tmp = os.path.join(out, lang, "." + name[:-3] + ".print.html")
                with open(tmp, "w", encoding="utf-8") as f:
                    f.write(page(head, body, lang, True))
                pdf = htm[:-5] + ".pdf"
                r = subprocess.run([exe, tmp, pdf] + list(PDF_MARGINS), capture_output=True, text=True)
                os.remove(tmp)
                if r.returncode != 0:
                    raise SystemExit("PDF failed for %s: %s" % (name, r.stderr.strip()))
                print(os.path.relpath(pdf, REPO) if pdf.startswith(REPO) else pdf)
    with open(os.path.join(out, "index.html"), "w", encoding="utf-8") as f:   # the contents: each book, chapter and section
        rows, last = [], None
        for lang, hd, h, body in made:
            if (lang, hd.get("book")) != last:
                rows.append('%s<h2%s>%s</h2>' % ("" if last is None else "</div>", ' id="%s"' % lang if last is None or last[0] != lang else "",
                                                  html.escape(hd.get("book", ""))))
                rows.append('<div class="toc">')
                last = (lang, hd.get("book"))
            url = "%s/%s" % (lang, os.path.basename(h))
            secs = re.findall(r'<h2 id="(s\d+)">(?:<span class="sec">.*?</span>)?(.*?)</h2>', body, re.S)
            rows.append('<p style="margin:14px 0 2px"><b style="color:var(--red)">%s</b>　<a href="%s"><b>%s</b></a></p><p style="margin:0;font-size:13.5px">%s</p>'
                        % (html.escape(hd.get("chapter", "")), url, html.escape(hd.get("title", "")),
                           " · ".join('<a href="%s#%s">%s</a>' % (url, i, re.sub(r"</?a[^>]*>", "", s)) for i, s in secs)))
        f.write('<!DOCTYPE html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">'
                '<title>Sophicfire tutorials</title><link rel="stylesheet" href="style/book.css">'
                '<style>.toc a{color:inherit;text-decoration:none}.toc a:hover{color:var(--red)}</style></head><body><main>'
                '<h1 style="font-family:var(--serif)">Sophicfire</h1><p><a href="#zh">中文</a> · <a href="#en">English</a></p>%s</div></main></body></html>\n' % "".join(rows))


if __name__ == "__main__":
    main()
