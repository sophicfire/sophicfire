# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Integrity check: every action, submenu and toolbar the layout refers to must exist.
Usage: python3 tools/registry/check_registry.py   (exit code 1 on problems)"""
import re
import json, os, sys, collections
R = os.path.join(os.path.dirname(__file__), '..', '..', 'registry')
cmds = {c['id']: c for c in json.load(open(os.path.join(R, 'commands.json')))['commands']}
acts = {a['id']: a for a in json.load(open(os.path.join(R, 'actions.json')))['actions']}
L = json.load(open(os.path.join(R, 'layouts', 'default.json')))
menus = {m['id'] for m in L['menus']}
tbs = {t['id'] for t in L['toolbars']}
problems, flyouts_missing = [], set()

def resolve(aid, where):
    if aid in cmds: return
    if aid in acts and acts[aid]['command'] in cmds: return
    problems.append(f'{where}: action {aid} not found')

for m in L['menus']:
    for it in m['items']:
        if 'action' in it: resolve(it['action'], m['id'])
        if 'submenu' in it and it['submenu'] not in menus: problems.append(f"{m['id']}: submenu {it['submenu']} missing")
for t in L['toolbars']:
    for b in t['buttons']:
        resolve(b['left'], t['id'])
        if b.get('right'): resolve(b['right'], t['id'])
        if b.get('flyout') and b['flyout'] not in tbs: flyouts_missing.add(b['flyout'])
for m in L['menubar']:
    if m not in menus: problems.append(f'menubar: {m} missing')
for t in L['toolbar_tabs'] + [s['toolbar'] for s in L['sidebar_tabs']]:
    if t not in tbs: problems.append(f'toolbar {t} missing')
names = collections.Counter(c['name'].lower() for c in cmds.values())
dups = [n for n, k in names.items() if k > 1]

print(f'commands {len(cmds)}, actions {len(acts)}, menus {len(menus)}, toolbars {len(tbs)}')
print(f'status: {dict(collections.Counter(c["status"] for c in cmds.values()))}')
print(f'flyout toolbars: {sum(1 for t in L["toolbars"] if t.get("flyout"))}')
for f in sorted(flyouts_missing): problems.append(f'flyout {f}: no such toolbar')
if dups: problems.append(f'duplicate typed names: {dups[:10]}')
# A way of running a command marked as working needs its own icon (on a toolbar). Its command may be
# planned: some options can work before the bare command does (View > Zoom's Zoom Extents, say).
on_toolbars = {b['left'] for t in L['toolbars'] for b in t['buttons']}  # a button shows its left action's icon
for a in acts.values():
    if a.get('status') in ('done', 'partial'):
        if a['id'] in on_toolbars and not os.path.exists(os.path.join(R, '..', 'assets', 'icons', a['id'] + '.svg')):
            problems.append(f"action {a['id']}: {a['status']} but has no icon of its own")
# Left sidebar: each command has one home (docs/commands/sidebar_dedup.md). Allowed: a flyout holding the
# command of the button that opens it, and several buttons opening the same group.
T = {t['id']: t for t in L['toolbars']}
def reach(roots):
    out, todo = [], list(roots)
    while todo:
        t = todo.pop(0)
        if t in out or t not in T: continue
        out.append(t)
        todo += [b['flyout'] for b in T[t]['buttons'] if b.get('flyout')]
    return out
def holds(t, a): return any(a in (b['left'], b.get('right')) for b in T[t]['buttons'])
side_slots = collections.defaultdict(list)
for t in reach([s['toolbar'] for s in L['sidebar_tabs']]):
    for b in T[t]['buttons']:
        for a in (b['left'], b.get('right')):
            if a: side_slots[a].append((t, b.get('flyout')))
for a, v in side_slots.items():
    places = {(f if holds(f, a) else 'opens ' + f) if f else t for t, f in v}
    places -= {t for t, f in v if f in places}  # Box opens Box's flyout, which opens Box's variants
    if len(places) > 1: problems.append(f'sidebar: {a} in {sorted(places)}')
print(f'sidebar: {sum(map(len, side_slots.values()))} places, {len(side_slots)} commands')
# Sidebar copies (tb.side.*) exist so the top tabs keep their content: no tab may reach one.
for t in reach(L['toolbar_tabs']):
    if t.startswith('tb.side.'): problems.append(f'top tabs reach sidebar copy {t}')
# No product names of Rhino's maker in anything the user sees or types (docs/commands/product_names.md).
_foreign = re.compile(r'rhino|mcneel|grasshopper', re.I)
def _seen(o, where):
    if isinstance(o, dict):
        for k, v in o.items():
            if k in ('label', 'right_label', 'title', 'name') and isinstance(v, str) and _foreign.search(v):
                problems.append(f'{where}: "{v}" names a Rhino product')
            _seen(v, where)
    elif isinstance(o, list):
        for x in o: _seen(x, where)
_seen(L, 'layout')
_seen(list(cmds.values()), 'commands')
_seen(list(acts.values()), 'actions')
for p in problems: print('PROBLEM', p)
print('OK' if not problems else f'{len(problems)} problems')
sys.exit(1 if problems else 0)
