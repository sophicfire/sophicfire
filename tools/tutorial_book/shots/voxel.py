#!/usr/bin/env python3
# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
"""Card 58D-3: the pictures of the Voxel chapter (docs/tutorials/book/<lang>/sophicfire-voxel.md): objects filled with
blocks, blocks placed by clicks, a picture of our own made into blocks, hollowing and solids.

    python3 tools/tutorial_book/shots/voxel.py [--app PATH] [--lang zh|en] [--no-views]

Voxel objects are shot in the Balloon display (a light grey studio), which shows their colours.
"""
import os
import struct
import time
import zlib

import own_lib

EYE, TARGET = [110, -135, 100], [0, 0, 14]
DISPLAY = "Balloon"

# A 16 x 16 picture drawn here, one letter a pixel: . background, r red, o orange, y yellow, g green, b brown.
ICON = [
    "................",
    "......gg........",
    ".......gg.......",
    "....rrrgrrr.....",
    "...rrrrrrrrr....",
    "..rrorrrrrrrr...",
    "..rorrrrrrrrr...",
    "..rrrrrrrrrrr...",
    "..rrrrrrrrrrr...",
    "..rrrrrrrrrrr...",
    "...rrrrrrrrr....",
    "...rrrrrrrrr....",
    "....rrrrrrr.....",
    ".....rr.rr......",
    "................",
    "................",
]
COLOURS = {".": (255, 255, 255), "r": (214, 52, 44), "o": (250, 160, 120), "y": (240, 200, 40), "g": (70, 150, 60),
           "b": (120, 80, 40)}


def write_icon(path, cell=1):
    rows = []
    for line in ICON:
        px = b"".join(bytes(COLOURS[c]) * cell for c in line)
        rows += [b"\x00" + px] * cell
    w, h = len(ICON[0]) * cell, len(ICON) * cell

    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(b"".join(rows))) + chunk(b"IEND", b""))


def shoot_voxel(s, views):
    s.camera(EYE, TARGET)
    if views:
        # 1 objects filled with blocks
        s.clear()
        # the blocks take the objects' display colour: here from two coloured layers
        s.batch({"command": "-Layer New Clay #c8a47e", "inputs": ["Enter"]}, {"command": "-Layer New Stone #9ba3a8", "inputs": ["Enter"]},
                "Sphere 0,0,22 22", "SelLast", "ChangeLayer Clay", "SelNone", "Box -30,-30,0 30,30,0 6", "SelLast", "ChangeLayer Stone",
                "SelAll", "VoxelFromObjects CellSize=3 DeleteInput=Yes Enter", "SelNone")
        v = s.last_id()
        s.fit([v])  # the plate's near corner was cut off
        s.shot("voxel/from_objects.png", display=DISPLAY)
        s.select([v])
        s.batch("VoxelHollow Enter", "SelNone")
        s.select([v])
        s.batch("VoxelToMesh Style=Cubes Enter", "SelNone")
        s.hide([v])
        s.shot("voxel/cubes.png", display=DISPLAY)
        s.camera(EYE, TARGET)
        # 2 blocks placed by clicks on the base plate, then on the blocks
        s.clear()
        s.ask({"cmd": "run", "text": "VoxelEdit CellSize=6 GridSize=12 Color=#d67848"})
        s.wait_prompt()
        s.ask({"cmd": "key", "key": "Enter"})  # a new voxel object
        time.sleep(0.5)
        # a small L of blocks on the plate, then a second layer on two of them
        for x, y, z in [(-2, 0, 0), (-1, 0, 0), (0, 0, 0), (1, 0, 0), (2, 0, 0), (2, 1, 0), (2, 2, 0), (-2, 0, 1), (2, 2, 1)]:
            s.click([x * 6 + 3, y * 6 + 3, z * 6])
            time.sleep(0.15)
        s.ask({"cmd": "key", "key": "Enter"})
        time.sleep(0.4)
        s.run("SelNone")
        s.shot("voxel/edit.png", display=DISPLAY)
        # 3 a picture made into blocks
        s.clear()
        src = os.path.join(s.scratch, "apple.png")
        write_icon(src)
        big = os.path.join(own_lib.IMG, "voxel", "apple_icon.png")
        os.makedirs(os.path.dirname(big), exist_ok=True)
        write_icon(big, cell=16)
        s.ask({"cmd": "run", "text": "VoxelFromImage Resolution=16 Thickness=6 Colors=5 CellSize=3 " + src})
        time.sleep(1)
        s.ask({"cmd": "key", "key": "Enter"})
        time.sleep(1)
        s.run("SelNone")
        s.shot("voxel/from_image.png", display=DISPLAY)
        s.shot("voxel/hero.png", display=DISPLAY)
    s.clear()
    s.tab_shot("Voxel", "voxel_tab.png")


if __name__ == "__main__":
    own_lib.main(shoot_voxel, doc=__doc__.split("\n")[0])
