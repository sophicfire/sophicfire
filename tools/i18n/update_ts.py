# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Bring translations/dnurbs_<lang>.ts up to date with the texts wrapped in the sources (docs/commands/languages.md).

Usage: python3 tools/i18n/update_ts.py [--lang zh_CN] [--add table.json ...]

Every text wrapped in qtr(...) / dn::tr(...) gets an entry (one context, "DNURBS"); new ones are left unfinished (shown
in English until translated). A text not found wrapped keeps its translation and its state: many are shown through a
variable, trArgs or the registry's data, which this scan does not see, and lrelease leaves out the ones marked vanished.
--mark-vanished marks them all the same (look at the list before committing that).
--add merges {"English source": "translation"} tables into the file (used when translating many texts at once). The .ts
opens in Qt Linguist too; the build compiles it with lrelease.
"""
import argparse
import json
import os
import sys
import xml.etree.ElementTree as ET

sys.path.insert(0, os.path.dirname(__file__))
from i18n_strings import ROOT, wrapped_texts  # noqa: E402

CONTEXT = 'DNURBS'


def ts_path(lang):
    return os.path.join(ROOT, 'translations', f'dnurbs_{lang}.ts')


def read_ts(path):
    """{source: (translation, kind)}; kind '' (done), 'unfinished' or 'vanished'."""
    out = {}
    if not os.path.exists(path):
        return out
    root = ET.parse(path).getroot()
    for ctx in root.iter('context'):
        for msg in ctx.iter('message'):
            src = msg.findtext('source') or ''
            if msg.findtext('comment'):
                src += '\x04' + msg.findtext('comment')
            tr = msg.find('translation')
            out[src] = ((tr.text or '') if tr is not None else '', (tr.get('type') or '') if tr is not None else 'unfinished')
    return out


def esc(s):
    return (s.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;').replace('"', '&quot;')
            .replace("'", '&apos;'))


def write_ts(path, lang, entries):
    lines = ['<?xml version="1.0" encoding="utf-8"?>', '<!DOCTYPE TS>', f'<TS version="2.1" language="{lang}" sourcelanguage="en">',
             '<context>', f'    <name>{CONTEXT}</name>']
    for src in sorted(entries):
        tr, kind = entries[src]
        attr = f' type="{kind}"' if kind else ''
        text, _, comment = src.partition('\x04')
        lines += ['    <message>', f'        <source>{esc(text)}</source>']
        if comment:
            lines.append(f'        <comment>{esc(comment)}</comment>')
        lines += [f'        <translation{attr}>{esc(tr)}</translation>', '    </message>']
    lines += ['</context>', '</TS>', '']
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--lang', default='zh_CN')
    ap.add_argument('--mark-vanished', action='store_true', help='mark the texts not found wrapped as vanished: they are no longer shown')
    ap.add_argument('--drop-vanished', action='store_true', help='forget translations of texts no longer in the sources')
    ap.add_argument('--add', action='append', default=[], help='a JSON table {source: translation} to merge in')
    a = ap.parse_args()

    path = ts_path(a.lang)
    old = read_ts(path)
    added = {}
    for t in a.add:
        with open(t, encoding='utf-8') as f:
            added.update(json.load(f))
    used = wrapped_texts()

    entries = {}
    for src in used:
        tr, kind = old.get(src, ('', 'unfinished'))
        if added.get(src):
            tr, kind = added[src], ''
        if kind == 'vanished':
            kind = '' if tr else 'unfinished'
        if not tr:
            kind = 'unfinished'
        entries[src] = (tr, kind)
    for src, (tr, kind) in old.items():
        if src not in used and tr and not a.drop_vanished:
            entries[src] = (tr, 'vanished' if a.mark_vanished else kind)
    write_ts(path, a.lang, entries)

    done = sum(1 for s in used if entries[s][1] == '')
    print(f'{os.path.relpath(path, ROOT)}: {len(used)} texts, {done} translated, {len(used) - done} unfinished, '
          f'{sum(1 for e in entries.values() if e[1] == "vanished")} vanished')
    unknown = [s for s in added if s not in used]
    if unknown:
        print(f'{len(unknown)} added translations match no wrapped text, e.g. {unknown[:3]}')


if __name__ == '__main__':
    main()
