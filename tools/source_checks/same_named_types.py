#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Types defined differently under one name in more than one file.

A struct, class, union or enum defined at namespace scope under the same qualified name in two files, with bodies that
differ, breaks C++'s one-definition rule once both end up in one program: the linker keeps one copy of each of the
type's implicit functions (constructor, destructor, assignment, the std::vector made of it) and uses it for both
types. Nothing warns. Found 2026-12-24 (docs/commands/same_named_types.md): in the Mac build the destructor of the
curve command's ConnectResult was the one run on the surface command's ConnectResult, and a debug build on Linux
crashed at start from the two CurveEnd.

Read roughly: comments and strings taken out, braces counted. Left out: types in anonymous namespaces, types inside
functions and classes, templates, a nested type defined outside its class (struct Outer::Impl {). A name defined
twice with the same body (a header read through two paths) is not reported.

    python3 tools/source_checks/same_named_types.py            # src and tests of this repository
    python3 tools/source_checks/same_named_types.py DIR ...    # other folders, relative to the repository

Exit code 1 when any are found.
"""
import os, re, sys, hashlib, collections
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DIRS = sys.argv[1:] or ["src", "tests"]
def strip(src):
    out = []
    i, n = 0, len(src)
    while i < n:
        c = src[i]
        if src.startswith("//", i):
            j = src.find("\n", i); j = n if j < 0 else j
            i = j
        elif src.startswith("/*", i):
            j = src.find("*/", i + 2); j = n - 2 if j < 0 else j
            out.append("\n" * src.count("\n", i, j + 2)); i = j + 2
        elif c == 'R' and src.startswith('R"', i):
            m = re.match(r'R"([^(]*)\(', src[i:])
            if m:
                end = ")" + m.group(1) + '"'
                j = src.find(end, i); j = n - len(end) if j < 0 else j
                out.append('""' + "\n" * src.count("\n", i, j + len(end))); i = j + len(end)
            else:
                out.append(c); i += 1
        elif c == '"' or c == "'":
            j = i + 1
            while j < n and src[j] != c:
                j += 2 if src[j] == "\\" else 1
            out.append(c + c); i = j + 1
        else:
            out.append(c); i += 1
    return "".join(out)
defs = collections.defaultdict(list)
head = re.compile(r'\b(struct|class|union|enum\s+class|enum\s+struct|enum)\s+(?:\[\[[^\]]*\]\]\s*)?([A-Za-z_]\w*)\s*(?:final\s*)?(?::(?!:)[^;{()]*)?\{')
nsre = re.compile(r'\b(?:inline\s+)?namespace\s*([A-Za-z_][\w:]*)?\s*\{')
for d in DIRS:
    for base, _, files in os.walk(os.path.join(ROOT, d)):
        if "/third_party" in base or "/build" in base: continue
        for f in files:
            if not f.endswith((".h", ".hpp", ".cpp", ".mm", ".cc")): continue
            path = os.path.join(base, f)
            try: text = strip(open(path, encoding="utf-8", errors="replace").read())
            except Exception: continue
            # walk
            stack = []      # entries: ("ns", name or None) / ("other",)
            i, n = 0, len(text)
            while i < n:
                c = text[i]
                if c == "{":
                    # what opens here?
                    pre = text[max(0, i - 400):i + 1]
                    m = None
                    for mm in nsre.finditer(pre): m = mm
                    if m and m.end() == len(pre):
                        stack.append(("ns", m.group(1)))
                    else:
                        h = None
                        for mm in head.finditer(pre): h = mm
                        atns = all(s[0] == "ns" for s in stack)
                        if h and h.end() == len(pre) and atns and not re.search(r'\btemplate\s*<[^{};]*$', pre[:h.start()]):
                            # body
                            depth, j = 1, i + 1
                            while j < n and depth:
                                if text[j] == "{": depth += 1
                                elif text[j] == "}": depth -= 1
                                j += 1
                            anon = any(s[0] == "ns" and s[1] is None for s in stack)
                            if not anon:
                                q = "::".join(s[1] for s in stack if s[1]) + "::" + h.group(2)
                                body = re.sub(r"\s+", "", text[i:j])
                                defs[q].append((os.path.relpath(path, ROOT), text.count("\n", 0, i) + 1, hashlib.md5(body.encode()).hexdigest()[:8], len(body)))
                        stack.append(("other",))
                elif c == "}":
                    if stack: stack.pop()
                i += 1
bad = 0
for q, ds in sorted(defs.items()):
    files = {d[0] for d in ds}
    hashes = {d[2] for d in ds}
    if len(files) > 1 and len(hashes) > 1:
        bad += 1
        print(q)
        for d in ds: print("    %s:%d  (%s, %d chars)" % d)
print(bad, "names defined differently in more than one file;", len(defs), "names read")
sys.exit(1 if bad else 0)
