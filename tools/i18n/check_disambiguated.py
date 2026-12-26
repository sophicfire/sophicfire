# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""A word translated only with a disambiguation must not also be shown plainly (修正 2026-11-24).

When a source text has only disambiguated entries in the .ts (qtrAs("sculpt brush", "Standard")), lrelease stores the
translation without its comment, so a plain lookup of the same word (the Standard toolbar tab) gets it: the tab showed
推. Every such word that the registry also shows plainly (data/i18n/names_<lang>.json) needs a plain, finished entry of
its own (listed in src/Language.cpp kPlainToo). Exits 1 naming the missing ones.
"""
import json
import os
import sys
import xml.etree.ElementTree as ET

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    bad = []
    ts_dir = os.path.join(ROOT, 'translations')
    for fn in sorted(os.listdir(ts_dir)):
        if not (fn.startswith('dnurbs_') and fn.endswith('.ts')):
            continue
        lang = fn[len('dnurbs_'):-3]
        names_path = os.path.join(ROOT, 'data', 'i18n', f'names_{lang}.json')
        names = json.load(open(names_path, encoding='utf-8')) if os.path.exists(names_path) else {}
        plain, commented = set(), set()
        for msg in ET.parse(os.path.join(ts_dir, fn)).getroot().iter('message'):
            tr = msg.find('translation')
            if tr is not None and tr.get('type') in ('vanished', 'obsolete'):
                if msg.findtext('comment') and tr.text:
                    # 2026-12-26: update_ts.py does not see these (qtrTab, qtrMenu ... look them up by a variable) and
                    # marked them: the Cut tab read 剪切 again. Take the mark off, or the entry out if it is unused.
                    bad.append(f'{fn}: "{msg.findtext("source")}" ({msg.findtext("comment")}) is marked {tr.get("type")}: it is not shown')
                continue  # not compiled
            src = msg.findtext('source') or ''
            (commented if msg.findtext('comment') else plain).add(src)
        for src in sorted(commented - plain):
            if src in names:
                bad.append(f'{fn}: "{src}" has only disambiguated entries but is shown plainly as "{names[src]}"; '
                           f'add it to kPlainToo in src/Language.cpp and translate it')
    for b in bad:
        print(b)
    print(f'{len(bad)} problems')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
