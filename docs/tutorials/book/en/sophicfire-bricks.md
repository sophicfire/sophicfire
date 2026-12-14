---
book: Sophicfire Guide
chapter: 23
title: Bricks: forms built from bricks that fit
kicker: Standard sizes, every layer's joints staggered, the parts counted, built step by step
---

::lead
`Bricks` turns a form into a brick model you could really build: every piece a standard-size brick or plate with studs on top, each layer's joints staggered over the one below, so it holds together. It also tells you how many pieces you need, of what size and colour, where a part hangs on by a single joint, and it shows the model layer by layer to build from.
::

::learn In this chapter
- `Bricks`: meshes, SubD, surfaces and polysurfaces built in bricks or plates
- Size and colour: `Units`, `Studs`, `Palette`
- `BricksParts`: the parts list
- `BricksSteps`: the building steps, layer by layer
::

::hero bricks/hero.png
A small house, a block with a triangular roof, built from standard bricks.
::

## The Bricks tab

::step {lang}/bricks_tab.png frame
The Bricks tab has just three buttons:

- ((1)) build in bricks;
- ((2)) the parts list;
- ((3)) the building steps.
mark 42,82,26 1
mark 106,82,26 2
mark 170,82,26 3
::

## From a form to bricks

::pair
bricks/shape.png | The form: a block and a triangular prism joined into a small house
bricks/bricks.png | After Bricks: standard bricks, the roof stepping in course by course
::

::step bricks/shape.png
First the form. A house 96 × 64 × 40, its roof a triangular prism, the two joined:

```
Box -48,-32,0 48,32,0 40
Polyline -56,-36,40 -56,36,40 -56,0,72 -56,-36,40 Enter
ExtrudeCrv Solid=Yes 112
BooleanUnion
```

(Select the triangle before `ExtrudeCrv`, and the block and the prism before `BooleanUnion`.)
::

::step bricks/bricks.png
Select the house and run:

```
Bricks Mode=Bricks Units=Real Enter
```

The `Enter` at the end builds it. Without it, the view first shows the bricks laid out and the command line says how many pieces, how many layers, whether it is all one piece and how many weak spots; changing an option lays them out again, and Return builds when you are happy.

- `Units=Real` uses standard sizes: studs 8 mm apart, bricks 9.6 mm high (converted to the file's units); a number sets your own stud spacing, everything else in proportion;
- `Studs=` with a number scales the form to that many studs across; `Model` keeps its size;
- spots held by a single joint are marked with magenta dots, overhanging parts with orange ones.

The bricks go on layers "Bricks::Layer 01", "Bricks::Layer 02" …, and the whole model is one group.
::

::tip How the bricks are laid
A first greedy pass uses the largest bricks it can in each layer, joints staggered over the layer below; then it tries random improvements `Iterations` times (1000 by default) for fewer pieces and a stronger model. A dozen brick sizes from 1×1 to 2×8 are used, either way round.
::

## Plates and colours

::pair
bricks/bricks.png | Mode=Bricks: 9.6 mm a layer
bricks/plates.png | Mode=Plates: 3.2 mm a layer, finer steps on slopes
::

::step bricks/plates.png
`Mode=Plates` uses plates, a third of a brick's height, so the same form has more layers and a sloping roof comes out smoother:

```
Bricks Mode=Plates Units=Real Enter
```

Colours come from the form's display colour, matched to the nearest brick colour. `Palette=Standard` uses only the 22 common colours built in, `Own` only colours you added (`AddColor=#rrggbb:name`), `All` both.
::

## Parts list and building steps

::hero bricks/steps.png
BricksSteps: the current layer shown as usual, the layers below faded, the ones above hidden for now.
::

::step bricks/steps.png
`BricksSteps` shows the model one layer at a time:

```
BricksSteps Ghost=Yes
```

Step 1 shows only the bottom layer; each Return (or `Next`) goes up one. `Previous`, `First`, `Last` and `Step=5` jump around. Return or [[Esc]] on the last step ends it, and every layer is shown again.
::

::step
`BricksParts` opens the parts list: one row per kind of part with its count, size, brick or plate, colour and colour value, and a total at the bottom. Take that list along to gather the pieces.
::

::ai Letting AI do it
`Bricks` runs on the selection, so an AI uses it directly, and the counts of pieces, layers and weak spots in its answer are the check. For a sturdier model the AI can raise `Iterations`, or thicken thin parts of the form before building. There is also a `Bricks` node of the same name for node graphs, where the bricks follow when the form changes.
::

::recap Recap
- `Bricks` builds a form in standard bricks (`Mode=Bricks`) or plates (`Mode=Plates`) with staggered joints.
- `Units` sets the sizes, `Studs` the overall size, `Palette` the colours.
- `BricksParts` lists the parts, `BricksSteps` shows the building layer by layer.
::

**Try it**: draw a ball of radius 40 and build it with `Bricks Mode=Plates Studs=12 Enter` into a ball 12 studs across; then use `BricksSteps` to see how many layers it has and which is the widest.
