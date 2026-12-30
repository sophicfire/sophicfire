#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""All tests of one test program on Windows or Linux, in several processes: python tests/windows/run_tests.py build/dnurbs_tests.exe
[--jobs 3] [--quiet-limit 150] [--limit 1500]. A test that crashes, or says nothing for too long, is written down and the rest goes on
after it; after --limit seconds in all, it stops and says which were not run. The whole output goes to <program>.log beside the
current folder, part by part; the failures and their lines to the screen at once, the slowest tests at the end."""
import argparse
import bisect
import os
import re
import subprocess
import sys
import threading
import time


def symbols(exe):
    path = os.path.splitext(exe)[0] + '.map'
    out = []
    if os.path.isfile(path):
        base = None
        for line in open(path, encoding='utf-8', errors='replace'):
            m = re.match(r'\s*Preferred load address is ([0-9a-fA-F]+)', line)
            if m:
                base = int(m.group(1), 16)
            m = re.match(r'\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s', line)
            if m and base is not None:
                out.append((int(m.group(2), 16) - base, m.group(1)))
    return sorted(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('exe')
    ap.add_argument('--jobs', type=int, default=3)
    ap.add_argument('--quiet-limit', type=float, default=150)
    ap.add_argument('--skip', help='a file with names of tests to leave out')
    ap.add_argument('--limit', type=float, default=1500)
    ap.add_argument('--share', default='0/1', help='only every nth part: 1/4 is the second of four machines')
    a = ap.parse_args()
    if a.skip:
        os.environ['DNURBS_TEST_SKIP'] = os.path.abspath(a.skip)
    name = os.path.splitext(os.path.basename(a.exe))[0]
    count = int(subprocess.run([a.exe, '--count'], capture_output=True, text=True, check=True).stdout.split()[-1])
    size = 25
    parts = [(i, min(i + size, count)) for i in range(0, count, size)]
    mine, machines = (int(x) for x in a.share.split('/'))
    parts = parts[mine::machines]
    lock, bad, passed, took, unrun = threading.Lock(), [], [0], [], []
    began = time.time()
    log = open(name + '.log', 'w', encoding='utf-8')
    table = symbols(a.exe)
    keys = [k for k, _ in table]

    def named(m):
        at = int(m.group(1), 16)
        i = bisect.bisect_right(keys, at) - 1
        return '\n        ' + (table[i][1] if i >= 0 else m.group(1))

    def failed(b):  # with the lock held
        bad.append(b)
        if b.startswith('CRASH'):
            head, _, places = b.partition(' at ')
            b = head + (re.sub(r'(?<!\+)\b([0-9a-f]{4,})\b', named, places) if places and table else ' ' + places)
        print('[tests] ' + b, flush=True)

    def over():
        return time.time() - began > a.limit

    def one(first, last):
        while first < last:
            if over():
                with lock:
                    unrun.append('%d:%d' % (first, last))
                return
            text = []
            env = dict(os.environ, DNURBS_TEST_SLICE='%d:%d' % (first, last), DNURBS_TEST_SAY='1')
            # To a file, not a pipe: a program a test started and left behind would keep a pipe open for ever.
            path = '%s.%d.part' % (name, first)
            with open(path, 'wb') as to:
                p = subprocess.Popen([a.exe], env=env, stdout=to, stderr=subprocess.STDOUT)
            heard, running, lines, since, silent = [time.time()], None, [], time.time(), [False]

            def output():
                with open(path, 'rb') as f:
                    rest = b''
                    while True:
                        ended = p.poll() is not None
                        new = f.read()
                        *whole, rest = (rest + new).split(b'\n')
                        for x in whole:
                            yield x.decode('utf-8', 'replace').rstrip('\r') + '\n'
                        if ended and not new:
                            if rest:
                                yield rest.decode('utf-8', 'replace') + '\n'
                            return
                        if not ended and not new:
                            if time.time() - heard[0] > a.quiet_limit or over():
                                silent[0] = True
                                if os.name == 'nt':
                                    subprocess.run(['taskkill', '/T', '/F', '/PID', str(p.pid)], capture_output=True)
                                p.kill()
                                p.wait()
                            time.sleep(0.2)

            for line in output():
                heard[0] = time.time()
                text.append(line)
                m = re.match(r'RUN (\d+) (\S+)', line)
                if m:
                    running, lines, since = (int(m.group(1)), m.group(2)), [], time.time()
                    continue
                lines.append(line.rstrip())
                m = re.match(r'(PASS|FAIL) (\S+)$', line.rstrip())
                if m and running and m.group(2) == running[1]:
                    with lock:
                        took.append((time.time() - since, running[1]))
                        if m.group(1) == 'FAIL':
                            failed('FAIL  ' + running[1] + ''.join('\n      ' + x for x in lines if x.startswith('  FAIL'))[:1500])
                        else:
                            passed[0] += 1
                    running = None
            code = p.wait()
            with lock:
                log.write(''.join(text))
                log.flush()
            try:
                os.remove(path)
            except OSError:
                pass  # a program left behind still has it open
            if running is None:
                if code not in (0, 1):
                    with lock:
                        failed('ENDED with %d after tests %d:%d' % (code, first, last))
                break
            crash = next((x for x in lines if x.startswith('CRASH')), 'ended with %d' % code)
            if silent[0]:
                crash = 'stopped: silent for %.0f s' % (time.time() - heard[0])
            with lock:
                failed('CRASH %s: %s' % (running[1], crash))
            first = running[0] + 1

    todo = list(parts)

    def worker():
        while True:
            with lock:
                if not todo:
                    return
                first, last = todo.pop(0)
            one(first, last)

    started = time.time()
    threads = [threading.Thread(target=worker) for _ in range(a.jobs)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    log.close()
    with open(name + '.times', 'w', encoding='utf-8') as f:
        f.writelines('%.2f %s\n' % x for x in sorted(took, reverse=True))
    for t, n in sorted(took, reverse=True)[:12]:
        print('[tests] slow: %6.1f s  %s' % (t, n))
    if unrun:
        print('[tests] not run, out of time: ' + ' '.join(unrun))
    print('[tests] %s: %d tests, %d passed, %d not, %.0f s' % (name, count, passed[0], len(bad), time.time() - started))
    return 1 if bad or unrun else 0


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    sys.exit(main())
