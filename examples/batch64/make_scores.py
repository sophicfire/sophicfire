#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 64E (docs/commands/batch64_music_space.md "64E"): writes the three scores of the batch-64 examples as MusicXML,
note by note, from the tables below. Nothing is downloaded.

  bwv846.musicxml   Bach, Prelude in C major BWV 846 (public domain), bars 1-32 of 35: each bar one chord of five notes,
                    broken in the prelude's own figure (the same encoding as tests/music_scores_by_hand.h, which the
                    test music_64e_1 compares with this file)
  rondo.musicxml    a short rondo written for these examples: A B A C A, four bars each (A in C major, B calm half
                    notes, C a dense run of sixteenths in A minor, the climax)
  motif.musicxml    a five-note motif written for these examples and its variations: theme, transposition +5,
                    inversion, retrograde, retrograde inversion, augmentation x2, diminution x1/2, theme again (3/4)

    python3 examples/batch64/make_scores.py [FOLDER]     (default: next to this script)
"""
import os
import sys

NAMES = ["C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"]
ALTERS = [0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0]

# BWV 846 bars 1-32: the five notes of each bar's chord, lowest first (MIDI numbers, middle C = 60). The two lowest are
# the lower staff (held half; dotted eighth tied to a quarter after a sixteenth rest), the top three the upper staff's
# figure (an eighth rest, then the three notes twice), each half bar.
BWV846_CHORDS = [
    (60, 64, 67, 72, 76), (60, 62, 69, 74, 77), (59, 62, 67, 74, 77), (60, 64, 67, 72, 76),  # 1-4   C  Dm7/C  G7/B  C
    (60, 64, 69, 76, 81), (60, 62, 66, 69, 74), (59, 62, 67, 74, 79), (59, 60, 64, 67, 72),  # 5-8   Am/C  D7/C  G/B  Cmaj7/B
    (57, 60, 64, 67, 72), (50, 57, 62, 66, 72), (55, 59, 62, 67, 71), (55, 58, 64, 67, 73),  # 9-12  Am7  D7  G  C#dim7/G
    (53, 57, 62, 69, 74), (53, 56, 62, 65, 71), (52, 55, 60, 67, 72), (52, 53, 57, 60, 65),  # 13-16 Dm/F  Ddim7/F  C/E  Fmaj7/E
    (50, 53, 57, 60, 65), (43, 50, 55, 59, 65), (48, 52, 55, 60, 64), (48, 55, 58, 60, 64),  # 17-20 Dm7  G7  C  C7
    (41, 53, 57, 60, 64), (42, 48, 57, 60, 63), (44, 53, 59, 60, 62), (43, 53, 55, 59, 62),  # 21-24 Fmaj7  F#dim7  Ab  G7
    (43, 52, 55, 60, 64), (43, 50, 55, 60, 65), (43, 50, 55, 59, 65), (43, 51, 57, 60, 66),  # 25-28 the dominant pedal
    (43, 52, 55, 60, 67), (43, 50, 55, 60, 65), (43, 50, 55, 59, 65), (36, 48, 55, 58, 64),  # 29-32 ... C7 over C
]


def pitch(m):
    a = "<alter>1</alter>" if ALTERS[m % 12] else ""
    return "<pitch><step>%s</step>%s<octave>%d</octave></pitch>" % (NAMES[m % 12], a, m // 12 - 1)


def note(m, dur, voice, extra=""):
    return "<note>%s<duration>%d</duration>%s<voice>%d</voice></note>" % (pitch(m), dur, extra, voice)


def rest(dur, voice):
    return "<note><rest/><duration>%d</duration><voice>%d</voice></note>" % (dur, voice)


def head(title, part):
    return ('<?xml version="1.0" encoding="UTF-8"?>\n<score-partwise version="4.0"><work><work-title>%s</work-title></work>\n'
            '<part-list><score-part id="P1"><part-name>%s</part-name></score-part></part-list><part id="P1">\n' % (title, part))


def attributes(beats, divisions=4):
    return ("<attributes><divisions>%d</divisions><key><fifths>0</fifths></key><time><beats>%d</beats><beat-type>4</beat-type></time>"
            "</attributes>" % (divisions, beats))


def bwv846():
    x = head("Praeludium I (BWV 846), bars 1-32", "Clavier")
    for b, c in enumerate(BWV846_CHORDS):
        x += '<measure number="%d">' % (b + 1)
        if b == 0:
            x += attributes(4) + '<sound tempo="66"/>'
        for _ in range(2):  # each half bar; divisions 4: a sixteenth is 1
            x += rest(2, 1)
            for _ in range(2):
                x += note(c[2], 1, 1) + note(c[3], 1, 1) + note(c[4], 1, 1)
            x += "<backup><duration>8</duration></backup>" + note(c[0], 8, 5)
            x += ("<backup><duration>8</duration></backup>" + rest(1, 6) + note(c[1], 3, 6, '<tie type="start"/>')
                  + note(c[1], 4, 6, '<tie type="stop"/>'))
        x += "</measure>\n"
    return x + "</part></score-partwise>\n"


def one_line(title, beats, bars, tempo):
    """bars: [[(pitch or -1 for a rest, sixteenths), ...], ...]"""
    x = head(title, "Line")
    for b, bar in enumerate(bars):
        x += '<measure number="%d">' % (b + 1)
        if b == 0:
            x += attributes(beats) + '<sound tempo="%d"/>' % tempo
        for item in bar:
            p, d = item[0], item[1]
            tie = item[2] if len(item) > 2 else ""
            x += rest(d, 1) if p < 0 else note(p, d, 1, tie)
        x += "</measure>\n"
    return x + "</part></score-partwise>\n"


def quads(*ps):
    return [(p, 1) for p in ps]


RONDO_A = [[(72, 4), (76, 4), (79, 4), (76, 4)],
           [(77, 2), (76, 2), (74, 2), (72, 2), (74, 8)],
           [(72, 4), (76, 4), (79, 4), (84, 4)],
           [(83, 2), (79, 2), (77, 2), (74, 2), (72, 4), (-1, 4)]]
RONDO_B = [[(79, 8), (74, 8)],
           [(76, 8), (71, 8)],
           [(72, 8), (74, 4), (76, 4)],
           [(74, 12), (-1, 4)]]
RONDO_C = [quads(69, 72, 76, 81, 76, 72, 69, 72, 76, 81, 84, 81, 76, 72, 69, 64),
           quads(65, 69, 72, 77, 81, 77, 72, 69, 65, 69, 72, 74, 77, 74, 72, 69),
           quads(71, 74, 77, 83, 80, 77, 74, 71, 68, 71, 74, 77, 80, 83, 86, 83),
           quads(81, 76, 72, 69, 64, 69, 72, 76) + [(81, 4), (-1, 4)]]


def rondo():
    return one_line("Rondo for the batch-64 examples (A B A C A)", 4, RONDO_A + RONDO_B + RONDO_A + RONDO_C + RONDO_A, 112)


def motif():
    # 3/4, a bar is 12 sixteenths. The theme E4 q, G4 e, F4 e, A4 q, C5 h (+3 -2 +4 +3), then a quarter rest: two bars.
    def st(ps, ds, tail):
        return [(p, d) for p, d in zip(ps, ds)] + [(-1, tail)]
    theme = [64, 67, 65, 69, 72]
    run = [4, 2, 2, 4, 8]
    inv = [72, 69, 71, 67, 64]
    seq = (st(theme, run, 4)                                   # bars 1-2   theme
           + st([p + 5 for p in theme], run, 4)                # 3-4        transposition +5
           + st(inv, run, 4)                                   # 5-6        inversion (from C5)
           + st(theme[::-1], run[::-1], 4)                     # 7-8        retrograde
           + st(inv[::-1], run[::-1], 4)                       # 9-10       retrograde inversion
           + st(theme, [d * 2 for d in run], 8)                # 11-14      augmentation x2
           + st(theme, [d // 2 for d in run], 2)               # 15         diminution x1/2
           + st(theme, run, 4))                                # 16-17      the theme again
    bars, cur, used = [], [], 0
    for p, d in seq:
        tied = False
        while d > 0:  # a note across a bar line is tied over it
            take = min(d, 12 - used)
            d -= take
            tie = ('<tie type="stop"/>' if tied else "") + ('<tie type="start"/>' if d > 0 and p >= 0 else "")
            cur.append((p, take, tie if p >= 0 else ""))
            tied = True
            used += take
            if used == 12:
                bars.append(cur)
                cur, used = [], 0
    assert not cur
    return one_line("Motif and variations for the batch-64 examples", 3, bars, 96)


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
    for name, text in (("bwv846", bwv846()), ("rondo", rondo()), ("motif", motif())):
        path = os.path.join(folder, name + ".musicxml")
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        print(path)


if __name__ == "__main__":
    main()
