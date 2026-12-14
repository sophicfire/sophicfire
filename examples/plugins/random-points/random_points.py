# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Random Points in Box: the example plugin's command (docs/commands/plugins.md).
# Asks for two corners of a box and how many points, then adds that many points at random inside it (one undo step).
# Typed after the command's name, a number is the random seed: "RandomPointsInBox" then answers, or from a macro
# "RandomPointsInBox 0,0,0 10,10,10 50".
import random

import dnurbs_plugin as dn

first = dn.ask_point("First corner of the box")
if first is None:
    dn.cancel("no corner given")
second = dn.ask_point("Opposite corner", default=(first[0] + 10, first[1] + 10, first[2] + 10))
count = dn.ask_number("How many points", default=20, minimum=1, maximum=100000, integer=True)

seed = int(dn.args[0]) if dn.args else None
rng = random.Random(seed)
low = [min(first[i], second[i]) for i in range(3)]
high = [max(first[i], second[i]) for i in range(3)]
points = [tuple(rng.uniform(low[i], high[i]) for i in range(3)) for _ in range(count)]

ids = dn.add_points(points)
dn.select(ids)
print("Random Points in Box: %d points added" % len(ids))
