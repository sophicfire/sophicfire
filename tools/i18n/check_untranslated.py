# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""List interface text not ready for translation (docs/commands/languages.md, acceptance row 5).

Usage: python3 tools/i18n/check_untranslated.py [--lang zh_CN] [--list] [--strict]

Reports, per source file, texts a person reads that are not wrapped in qtr(...) / dn::tr(...) (found by where they are
used: a widget's text, a tooltip, a window title, say(), a prompt's text, a command's message ...; and any Chinese
literal), wrapped texts without a translation in translations/dnurbs_<lang>.ts, and registry names (menus, buttons, tabs)
without one in data/i18n/names_<lang>.json (command names stay English and are not counted).

tools/i18n/done_files.txt lists the files already converted. --strict exits 1 when one of them has unwrapped text or
when a wrapped text has no translation, so new code in a converted file is held to 0. A line with the comment
`// i18n: not shown` (a text that looks shown but is not: a key, a file name) or `// i18n: as is` (shown, the same in
every language: a language's own name) is passed over.
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(__file__))
from i18n_strings import LIT, ROOT, SRC, join_literals, source_files, strip_comments, wrapped_texts  # noqa: E402
from update_ts import read_ts, ts_path  # noqa: E402

CJK = re.compile(r'[　-〿一-鿿＀-￯]')
UI_CALLS = ('setText|setToolTip|setWindowTitle|setTitle|setPlaceholderText|setStatusTip|setWhatsThis|addAction|addMenu|'
            'addTab|insertTab|setTabText|setTabToolTip|addItem|addItems|insertItem|addRow|setHeaderLabels|'
            'setHorizontalHeaderLabels|setLabelText|showMessage|say|information|warning|critical|question|getText|'
            'getDouble|getInt|getItem|getSaveFileName|getOpenFileName|getExistingDirectory|QLabel|QPushButton|'
            'QCheckBox|QRadioButton|QGroupBox|QAction|QMenu|QToolButton|QToolBar|setSuffix|setPrefix|'
            'setSpecialValueText|setButtonText|setInformativeText|setDetailedText|showText|message|fail')
UI_CALL = re.compile(rf'\b(?:{UI_CALLS})\s*\(')
# Core: where a prompt's text or a message is made.
CORE_SITES = re.compile(r'(?:\.text\s*=|\btext\s*=|\bmsg\s*[+]?=|\bmessage\s*[+]?=|\bwhy\s*[+]?=|\bproblem\s*[+]?=|'
                        r'Step::State::\w+\s*,|\bcont\(\s*\{?|\bPrompt\s*\{|return\s*\{\s*)')
WRAP_CALL = re.compile(r'(?<![\w.>])(?:dn::)?q?tr(?:As)?\(')
LITERAL = re.compile(LIT)
NOT_SHOWN = ('// i18n: not shown', '// i18n: as is')


def balanced_end(text, start):
    """Index just past the parenthesis closing the one opened before `start`."""
    depth, i, n = 1, start, len(text)
    while i < n and depth:
        c = text[i]
        if c == '"':
            m = LITERAL.match(text, i)
            if m:
                i = m.end()
                continue
        if c == "'":
            m = re.compile(r"'(?:[^'\\\n]|\\.)*'").match(text, i)
            if m:
                i = m.end()
                continue
        depth += c == '('
        depth -= c == ')'
        i += 1
    return i


def wrapped_spans(text):
    spans = []
    for m in WRAP_CALL.finditer(text):
        spans.append((m.start(), balanced_end(text, m.end())))
    return spans


def inside(pos, spans):
    return any(a <= pos < b for a, b in spans)


def looks_shown(s):
    """A sentence or phrase a person reads (not a key, a name typed, a path or a style)."""
    if CJK.search(s):
        return True
    if not re.search(r'[A-Za-z]{2}', s) or ' ' not in s.strip():
        return False
    if re.search(r'[{};]\s*$|^\s*Q\w+\s*\{|^:/|^\w+/\w+$|https?://|\.(svg|png|json|3dm|ini)\b', s):
        return False
    return True


def unwrapped_in(path, text, core):
    lines = text.split('\n')
    code = strip_comments(text)
    spans = wrapped_spans(code)
    found = []

    def take(m):
        if inside(m.start(), spans):
            return
        s = join_literals(m.group(0))
        line_no = code.count('\n', 0, m.start()) + 1
        if any(m in lines[line_no - 1] for m in NOT_SHOWN):
            return
        if looks_shown(s):
            found.append((line_no, s))

    seen = set()
    sites = CORE_SITES if core else UI_CALL
    for site in sites.finditer(code):
        # The statement from the site to its end (the call's closing parenthesis, or the ';').
        end = balanced_end(code, site.end()) if site.group(0).endswith('(') else code.find(';', site.end())
        end = len(code) if end < 0 else end
        for m in LITERAL.finditer(code, site.end(), end):
            if m.start() not in seen:
                seen.add(m.start())
                take(m)
    # Any Chinese literal, wherever it is.
    for m in LITERAL.finditer(code):
        if m.start() not in seen and CJK.search(m.group(0)):
            seen.add(m.start())
            take(m)
    return sorted(set(found))


def is_command_name(label, commands=frozenset()):
    first = re.split(r'[ ,+]', label.strip())[0]
    if first.lower() in commands or 'locali' in label.lower() or 'translate' in label.lower():
        return True
    if re.fullmatch(r'[A-Z]+[A-Z][a-z]\w*', first):
        return True
    return bool(re.fullmatch(r'_?[A-Za-z0-9]*[a-z0-9][A-Z0-9][A-Za-z0-9]*', first)) or bool(re.fullmatch(r'[A-Z][a-z]+[A-Z]\w*', first))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--lang', default='zh_CN')
    ap.add_argument('--list', action='store_true', help='print every text, not only the counts')
    ap.add_argument('--strict', action='store_true')
    ap.add_argument('--translations', action='store_true', help='exit 1 when a wrapped text has no translation (ctest i18n_translated)')
    a = ap.parse_args()

    done_path = os.path.join(os.path.dirname(__file__), 'done_files.txt')
    done = set()
    if os.path.exists(done_path):
        with open(done_path, encoding='utf-8') as f:
            done = {ln.split('#')[0].strip() for ln in f if ln.split('#')[0].strip()}

    problems = 0
    print('== Unwrapped interface text (not in qtr / dn::tr)')
    total = 0
    for path in source_files():
        rel = os.path.relpath(path, ROOT)
        with open(path, encoding='utf-8') as f:
            text = f.read()
        found = unwrapped_in(path, text, core=rel.startswith('src/core/'))
        if not found:
            continue
        total += len(found)
        mark = ' [converted: must be 0]' if rel in done else ''
        if rel in done:
            problems += len(found)
        print(f'{len(found):5d}  {rel}{mark}')
        if a.list or rel in done:
            for ln, s in found:
                print(f'         {rel}:{ln}  {s!r}')
    missing_done = sorted(d for d in done if not os.path.exists(os.path.join(ROOT, d)))
    print(f'{total:5d}  in all ({len(done)} converted files listed in tools/i18n/done_files.txt)')
    for d in missing_done:
        print(f'         listed but missing: {d}')

    print(f'\n== Wrapped texts without a {a.lang} translation (translations/dnurbs_{a.lang}.ts)')
    ts = read_ts(ts_path(a.lang))
    used = wrapped_texts()
    untranslated = [s for s in used if not ts.get(s, ('', ''))[0] or ts[s][1] in ('unfinished', 'vanished', 'obsolete')]  # neither is compiled in
    print(f'{len(untranslated):5d}  of {len(used)} wrapped texts (run tools/i18n/update_ts.py after wrapping)')
    for s in sorted(untranslated) if a.list or a.strict or a.translations else []:
        print(f'         {s!r}  ({used[s][0]})')
    problems += len(untranslated)

    print(f'\n== Registry names without a {a.lang} name (data/i18n/names_{a.lang}.json)')
    with open(os.path.join(ROOT, 'registry', 'layouts', 'default.json'), encoding='utf-8') as f:
        lay = json.load(f)
    labels = set()
    for m in lay['menus']:
        labels.add(m['label'])
        labels.update(i['label'] for i in m['items'] if i.get('label'))
    for t in lay['toolbars']:
        labels.add(t['label'])
        for b in t['buttons']:
            labels.update(b[k] for k in ('label', 'right_label') if b.get(k))
    labels.update(s['label'] for s in lay['sidebar_tabs'])
    labels.update(lay['status_toggles'])
    names_path = os.path.join(ROOT, 'data', 'i18n', f'names_{a.lang}.json')
    names = json.load(open(names_path, encoding='utf-8')) if os.path.exists(names_path) else {}
    with open(os.path.join(ROOT, 'registry', 'commands.json'), encoding='utf-8') as f:
        commands = frozenset(c['name'].lower() for c in json.load(f)['commands'])
    missing = sorted(l for l in labels if l and not names.get(l) and not is_command_name(l, commands) and l != 'DNURBS')
    print(f'{len(missing):5d}  of {len(labels)} names (command names, which stay English, not counted)')
    for s in missing if a.list else []:
        print(f'         {s!r}')

    if a.translations and untranslated:
        return 1
    if a.strict and problems:
        print(f'\n{problems} problems in converted files or untranslated wrapped texts.')
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
