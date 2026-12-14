#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58K: the `mark X,Y,R N` lines of chapters 18 to 20, from `@marks PICTURE SPEC ...` lines in the chapter sources.

    NODEBOOK_POS=<folder> python3 tools/tutorial_book/shots/course_marks.py [--write]

A line `@marks diagrid.png 1=surface 2=members.box.Pattern` (specs as in marks.py) in docs/tutorials/book/<lang>/nodes-NN-*.md
is worked out against <lang>/nodes-NN/diagrid.png with marks.py, its picture origin moved for graphs drawn in comment
frames (the frame's padding and title band sit above and left of the first node). Without --write the lines are
printed; with it each chapter file gets the mark lines in place of its @marks lines, and its @marks source is kept in
<NODEBOOK_POS>/marks_<lang>_<file> so the marks can be worked out again after the pictures are shot again.
"""
import contextlib
import glob
import io
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import marks  # noqa: E402

BOOK = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(HERE))), "docs", "tutorials", "book")
FRAMED_ORIGIN = (99.0, 155.0)  # where the top left node's corner lands in a framed graph picture shot at scale 2
SHOWN = 732                   # a ::fig picture's width on the page (the 780 px column less its padding)


def lines_for(lang, chapter, spec, shown):
    pic, rest = spec.split(None, 1)
    marks.ORIGIN = FRAMED_ORIGIN  # used only for pictures shot before nodebook.py wrote their canvas rectangle (card 77H)
    out = io.StringIO()
    argv = sys.argv
    sys.argv = ["marks.py", "--shown", str(shown), "%s/%s/%s" % (lang, chapter, pic)] + rest.split()
    try:
        with contextlib.redirect_stdout(out):
            marks.main()
    finally:
        sys.argv = argv
    return out.getvalue().rstrip("\n").split("\n")


def main():
    write = "--write" in sys.argv
    pos = os.environ["NODEBOOK_POS"]
    for path in sorted(glob.glob(os.path.join(BOOK, "*", "nodes-1[89]-*.md")) + glob.glob(os.path.join(BOOK, "*", "nodes-20-*.md"))):
        lang = os.path.basename(os.path.dirname(path))
        chapter = re.match(r"(nodes-\d+)", os.path.basename(path)).group(1)
        src = path
        keep = os.path.join(pos, "marks_%s_%s" % (lang, os.path.basename(path)))
        if os.path.exists(keep):
            src = keep  # worked out again from the saved @marks source
        text = open(src, encoding="utf-8").read()
        out, natural = [], None
        for line in text.split("\n"):
            m = re.match(r"::fig \S+(.*)$", line)
            if m:
                f = re.search(r"natural=([\d.]+)", m.group(1))
                natural = float(f.group(1)) if f else None
            if line.startswith("@marks "):
                spec = line[len("@marks "):]
                shown = SHOWN
                if natural:  # a picture shown at that share of its own pixels
                    import struct
                    with open(os.path.join(BOOK, "img", lang, chapter, spec.split()[0]), "rb") as fh:
                        shown = struct.unpack(">II", fh.read(24)[16:24])[0] * natural
                out += lines_for(lang, chapter, spec, shown)
            else:
                out.append(line)
        if write:
            if src == path:
                with open(keep, "w", encoding="utf-8") as f:
                    f.write(text)
            with open(path, "w", encoding="utf-8") as f:
                f.write("\n".join(out))
            print(os.path.relpath(path, BOOK))
        else:
            print("\n".join(x for x in out if x.startswith("mark ")))


if __name__ == "__main__":
    main()
