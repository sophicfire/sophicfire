# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""The public form of a command card: how the command is used, without our working notes.

The cards in docs/commands are working documents (why, decisions, acceptance rows, what was done when). The app shows
them in Help (CommandHelp), so a release needs them, but only the part a person using the command wants: the title, the
command names the app finds the card by, and the sections on how it goes. public_card() returns that part, or None for
a document that has none (plans, scores, surveys). snapshot.py writes these into the public source, and a release is
built from there.
"""
import re

KEEP = re.compile(r'(流程|用法|怎么用|操作|行为|命令|选项|例子|规则|捕捉|情况|脚本|撤销|样子|画法|模式|面板内容|开关|布尔运算|Ortho)')
DROP = re.compile(r'为什么|范围|已定|定下|建议|验收|实现|修正|修改|补充|更新|完成|做完|结果|测试|留下|第.步|分.步|速度|性能|覆盖|手册|现在已经')
# Inside a section: from here on it is about the work (until the next heading).
STOP = re.compile(r'^\s*(?:#{3,}\s*)?(?:[-*]\s)?\**(实现|已定|定下|测试|验收|截图|还要手动|还没|修正|补充|做完|结果|按建议|为什么)')
# Tutorials in the app open these by name, with or without a command of their own.
# About finishing work, with commands in their heads all the same.
NOT_HELP = {'draw_partials_finish', 'buttons_finish'}
LESSONS = {'polyline_lines', 'select_delete', 'osnap', 'gumball', 'layers_panel', 'boolean', 'control_channel'}
HEAD = re.compile(r'^>\s*(\*\*)?(内部 ?ID|命令|入口)(\*\*)?\s*[：:]')
# A line with one of these is about the work, not the use.
NOTE = re.compile(
    r'20\d\d-\d\d-\d\d|用户|分支|合并|验收|这张卡|这次|上次|下一批|第 ?\d+ ?批|卡片|功能卡|已实现|未实现|以后再|还没做|待定|建议：|'
    r'录屏|逆向|RhinoCommon|实测|`?(src|tests|tools|docs|data|build)/|\.cpp|/Users/|/Volumes/|DONG|McNeel|\bcard \w+|worktree|scratchpad|不提交|testfiles|我(?!们|的节点)|还没实现|第二步：', re.I)


def stopped_by_heading(line):
    return bool(STOP.match(line)) or bool(DROP.search(line))


def public_card(text, name=''):
    if name in NOT_HELP:
        return None
    lines = text.replace('\r', '').split('\n')
    title = next((l[2:].strip() for l in lines if l.startswith('# ')), '')
    title = re.sub(r'^功能卡[：:]\s*', '', title)
    head = []
    for l in lines:
        if l.startswith('## '):
            break
        if HEAD.match(l):
            # only the names in ticks, which the app looks the card up by; the rest of the line may be a note
            kind = HEAD.match(l).group(2).replace('内部ID', '内部 ID')
            if kind == '入口':
                if not NOTE.search(l):
                    head.append(l)
                continue
            ticks = re.findall(r'`([^`]+)`', l)
            if ticks:
                head.append('> %s：%s' % (kind, '、'.join('`%s`' % t for t in ticks)))
    out, keep, fence, stop = [], False, False, False
    for l in lines:
        if l.startswith('```'):
            fence = not fence
        elif not fence and l.startswith('## '):
            part = re.sub(r'^##\s*[\d.、一二三四五六七八九十]*\s*', '', l)
            part = re.sub(r'（[^）]*(20\d\d|第.步)[^）]*）', '', part)
            keep = bool(KEEP.search(part)) and not DROP.search(part) and not NOTE.search(part)
            stop = False
            if keep:
                out += ['', '## ' + part]
            continue
        if not fence and l.startswith('### ') and not stopped_by_heading(l):
            stop = False
        if not fence and (STOP.match(l) or (l.startswith('### ') and DROP.search(l))):
            stop = True
        if keep and not stop and not NOTE.search(l):
            out.append(l)
    # a section, or a subsection, left with nothing in it goes too
    body = '\n'.join(out)
    for _ in range(3):
        body = re.sub(r'(^|\n)#{3,} [^\n]*\n\s*(?=\n#|\Z)', r'\1', body)
        body = re.sub(r'(^|\n)## [^\n]*\n\s*(?=\n## |\Z)', r'\1', body)
    body = re.sub(r'\n{3,}', '\n\n', body).strip()
    named = name in LESSONS or any('内部 ID' in h or '命令' in h for h in head)
    if not title or not named or len(body) < 60:
        return None
    text = '# %s\n\n%s\n\n%s\n' % (title, '\n'.join(head), body)
    return re.sub(r'\bDNURBS\b(?!_|::)', 'Sophicfire', text)
