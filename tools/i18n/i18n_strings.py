# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Finding the wrapped and unwrapped interface texts in DNURBS's sources (docs/commands/languages.md).

Wrapped: qtr("...") in the window's code (src/*.cpp), dn::tr("...") / tr("...") in the core (src/core). The first
argument is one string literal or several written side by side ("a" "b").
"""
import os
import re

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
SRC = os.path.join(ROOT, 'src')

# A C++ string literal (plain or u8), no raw strings.
LIT = r'(?:u8)?"(?:[^"\\\n]|\\.)*"'
LITS = rf'{LIT}(?:\s*{LIT})*'
WRAPPED = re.compile(rf'(?<![\w.>])(?:dn::)?q?tr\(\s*({LITS})')
# qtrAs("disambiguation", "source"): the same English meaning two things ("Open" a file, "Open" not closed).
WRAPPED_AS = re.compile(rf'(?<![\w.>])qtrAs\(\s*({LITS})\s*,\s*({LITS})')
# A text shown later through qtr(variable) (a title passed along and compared too): QT_TRANSLATE_NOOP("DNURBS", "...").
WRAPPED_NOOP = re.compile(rf'QT_TRANSLATE_NOOP\(\s*"DNURBS"\s*,\s*({LITS})')
SEP = '\x04'  # between a source and its disambiguation in the keys below
ONE_LIT = re.compile(LIT)
ESC = {'n': '\n', 't': '\t', '"': '"', "'": "'", '\\': '\\', '0': '\0', 'r': '\r'}


def unescape(lit):
    body = lit[3:-1] if lit.startswith('u8') else lit[1:-1]
    out, i = [], 0
    raw = body.encode('utf-8')
    buf = bytearray()
    while i < len(raw):
        c = raw[i:i + 1]
        if c == b'\\' and i + 1 < len(raw):
            n = chr(raw[i + 1])
            if n in 'uU':
                k = 4 if n == 'u' else 8
                buf += chr(int(raw[i + 2:i + 2 + k].decode(), 16)).encode('utf-8')
                i += 2 + k
                continue
            if n == 'x':
                m = re.match(rb'[0-9a-fA-F]+', raw[i + 2:])
                buf.append(int(m.group(0), 16) & 0xff)
                i += 2 + len(m.group(0))
                continue
            if n in '01234567' and n != '0' or (n == '0' and raw[i + 2:i + 3].isdigit()):
                m = re.match(rb'[0-7]{1,3}', raw[i + 1:])
                buf.append(int(m.group(0), 8) & 0xff)
                i += 1 + len(m.group(0))
                continue
            buf += ESC.get(n, n).encode('utf-8')
            i += 2
            continue
        buf += c
        i += 1
    return buf.decode('utf-8', errors='replace')


def join_literals(lits):
    return ''.join(unescape(m.group(0)) for m in ONE_LIT.finditer(lits))


def source_files():
    for dirpath, _, files in os.walk(SRC):
        for fn in sorted(files):
            if fn.endswith(('.cpp', '.h')):
                yield os.path.join(dirpath, fn)


def strip_comments(text):
    """The code with // and /* */ comments blanked (string literals kept), line breaks kept."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c == '"':
            m = re.compile(LIT).match(text, i)
            if m:
                out.append(m.group(0))
                i = m.end()
                continue
        if c == "'":
            m = re.compile(r"'(?:[^'\\\n]|\\.)*'").match(text, i)
            if m:
                out.append(m.group(0))
                i = m.end()
                continue
        if text.startswith('//', i):
            j = text.find('\n', i)
            j = n if j < 0 else j
            out.append(' ' * (j - i))
            i = j
            continue
        if text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r'[^\n]', ' ', text[i:j]))
            i = j
            continue
        out.append(c)
        i += 1
    return ''.join(out)


def wrapped_texts():
    """{source text: [file:line, ...]} for every wrapped text."""
    found = {}
    for path in source_files():
        with open(path, encoding='utf-8') as f:
            text = strip_comments(f.read())
        for m in WRAPPED.finditer(text):
            s = join_literals(m.group(1))
            if not s.strip():
                continue
            line = text.count('\n', 0, m.start()) + 1
            found.setdefault(s, []).append(f'{os.path.relpath(path, ROOT)}:{line}')
        for m in WRAPPED_NOOP.finditer(text):
            line = text.count('\n', 0, m.start()) + 1
            found.setdefault(join_literals(m.group(1)), []).append(f'{os.path.relpath(path, ROOT)}:{line}')
        for m in WRAPPED_AS.finditer(text):
            s = join_literals(m.group(2)) + SEP + join_literals(m.group(1))
            line = text.count('\n', 0, m.start()) + 1
            found.setdefault(s, []).append(f'{os.path.relpath(path, ROOT)}:{line}')
    return found
