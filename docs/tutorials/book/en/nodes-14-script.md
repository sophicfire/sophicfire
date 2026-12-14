---
book: Sophicfire Nodes
chapter: 14
title: Script nodes
kicker: An algorithm the library lacks, in a few lines of code
---

::lead
However large the node library, some algorithm is always missing: a sort by some rule of your own, a particular distribution, a calculation that loops many times. For those, write a **script node**. Sophicfire has two kinds. A JavaScript node runs in Sophicfire's own sandbox, with no files and no network; it is the one to use day to day. A Python node runs on your computer's python3 and can do anything, so its code is put in by you. This chapter writes four scripts and saves one of them as a node kind of your own.
::

::learn In this chapter
- JavaScript nodes: inputs are variables, same-named variables are outputs
- `dn` for geometry in a script, `print` for a log
- Item by item, or the whole list at once
- Python nodes
- Saving a node kind, to use again from My Nodes
::

::fig {lang}/nodes-14/diagram.svg
A script node in four steps: the inputs become variables, the code runs, the variables named like the outputs become the outputs; saved, it is a node kind of your own.
::

## A first script: a star

::hero nodes-14/ring_view.png
The 12 corners of a six-pointed star, tips at radius 24 and inner corners at 12, joined into a star.
::

::fig {lang}/nodes-14/ring.png
mark 456,95,14 1
mark 744,95,14 2
mark 1010,59,25 3
::
::step
Place a JavaScript Script node with two inputs, ((1)) `n` (Integer) and `r` (Number), and one output, ((2)) `pts` (Point). Double-click the node and write the code in the window that opens:

```
pts = [];
for (let i = 0; i < 2 * n; i++) {
  const a = Math.PI * i / n;
  const d = i % 2 ? r / 2 : r;
  const c = Math.cos(a), s = Math.sin(a);
  pts.push([d * c, d * s, 0]);
}
```

It goes round once placing 2n points, the even ones at radius r and the odd ones at half of it: outer and inner in turn make the tips and notches of a star.

There are only two rules: each input is a variable of the same name, and when the code has run, each output is whatever the variable of its name holds. An array gives several items; `[x, y, z]` is a point.

((3)) The output goes into a closed Polyline. Drag the n slider and the star changes from five points to six to eight.
::

## Geometry with dn

::hero nodes-14/tower_view.png
Nine circles stacked up, their radii rising and falling like a sine, lofted into a tower that swells and narrows.
::

::fig {lang}/nodes-14/tower.png
mark 600,125,12 1
mark 980,165,12 2
mark 980,205,12 3
::
::step
Inside a script, `dn` reads and makes geometry. This code makes ((1)) n circles, 6 apart in height, their radii between 8 and 16, then lofts them:

```
rings = [];
for (let i = 0; i < n; i++) {
  const r = 12 + 4 * Math.sin(i * 0.8);
  rings.push(dn.circle([0, 0, i * 6], r));
}
skin = dn.loft(rings);
print('rings: ' + rings.length);
```

((2)) Both outputs, `rings` and `skin`, are geometry. ((3)) What `print` writes comes out of the extra Log output; wire a panel to it to read it. When the code fails, the node turns red and names the line.

Type `dn.` in the code window for a list of every function with a note: circles, lofts, surface evaluation, closest points and more. Geometry coming in through an input goes straight to these functions.
::

## Item by item, or the whole list

::hero nodes-14/order_view.png
Below, six points joined in their own order cross over themselves. Above, the script has sorted them by angle round their centre and they join into a ring.
::

::fig {lang}/nodes-14/listinput.png
mark 340,218,14 1
mark 447,44,25 2
mark 1058,44,25 3
::
::step
A script node runs **item by item** by default: 100 numbers in, the code runs 100 times, its variable one item each time.

Some algorithms have to see everything at once, sorting for one. Give the input the type `pts:Point:list` and ((1)) it takes the whole list in one go: the variable `pts` is an array.

This code finds the centre of the six points, then sorts them by their angle about it:

```
let cx = 0, cy = 0;
for (const p of pts) {
  cx += p[0] / pts.length;
  cy += p[1] / pts.length;
}
const ang = (p) => Math.atan2(p[1] - cy, p[0] - cx);
loop = pts.slice().sort((a, b) => ang(a) - ang(b));
```

((2)) In their original order they make a knotted hexagon; ((3)) sorted, raised by 20 and joined, a clean one.
::

## Python nodes

::hero nodes-14/sunflower.png
220 points laid out by the golden angle, turn after turn, like the heart of a sunflower.
::

::fig {lang}/nodes-14/python.png
mark 447,44,25 1
mark 555,71,14 2
::
::step
((1)) A Python Script node keeps the same rules: inputs are variables, outputs are read from variables of the same name. This code places points by the golden angle, each one's distance from the centre growing with the square root of its index:

```
import math
pts = []
golden = math.pi * (3 - math.sqrt(5))
for i in range(n):
    r = 2.2 * math.sqrt(i)
    x = r * math.cos(i * golden)
    y = r * math.sin(i * golden)
    pts.append((x, y, 0))
```

((2)) 220 points, each with a small circle of radius 0.8.

A Python node runs your computer's python3, with nothing to stop it, so Sophicfire is more careful with it: an AI client cannot put code into a Python node by itself; you place it or confirm it. Choose Python when the graph already has Python nodes or when you need a Python library; otherwise use JavaScript.
::

::tip dn in Python
In Python the `dn` functions use underscores: `dn.surface_at(s, u, v)`, `dn.circle((0, 0, 0), 5)`. In JavaScript they are `dn.surfaceAt` and `dn.circle([0, 0, 0], 5)`.
::

## A node kind of your own

::hero nodes-14/mynode_view.png
The star saved as a node kind and given four radii: four nested five-pointed stars.
::

::fig {lang}/nodes-14/mynode.png
mark 600,59,25 1
mark 456,125,14 2
::
::step
For a script you will use again, save it as a node kind: select the script node, click Save as Node Kind… in the settings on the right, and give it a name and a line on what it does.

((1)) It appears under My Nodes in the node library and is used like any other node. Here it is called Star Points; ((2)) its radius gets a Series of four, grafted, for four stars.

Saved kinds live in the user nodes folder, which the Node Packs… window opens. Save again under the same name and every node of that kind in the graph follows.
::

::ai Let an AI do it
An AI client writes a JavaScript node and saves it as a kind in one call: `nodes op=savekind name="Star Points"` `description="..." language=javascript` `inputs="n:Integer;r:Number"` `outputs="pts:Point" code="..."`. The `kind` in the answer (such as `user:My Nodes/Star_Points`) goes straight into a `build`, and `nodes_kinds` finds it. `language=python` saves a Python kind, which needs Full access and asks you once, since every later use runs that Python.
::

::recap Recap
- A script node: inputs are same-named variables, and after the run same-named variables are the outputs.
- `dn` makes geometry in a script; `print` writes to the Log output.
- Item by item by default; add `:list` to a type for the whole list at once.
- JavaScript runs in a sandbox; Python runs on the local python3, with its code put in by you.
- Save as Node Kind… turns a script into a node under My Nodes.
::

**Try it**: rewrite the star's code with one more input, `k` (Number), so the inner corners sit at radius `r * k` instead of `r / 2`. What does the star become as k nears 1?

Next chapter: Subnets, node tools and examples.
