---
book: Sophicfire Guide
chapter: 15
title: Cut: drawing cutters on faces
kicker: Draw a shape, then cut, add, slice, inset or score with it, and change it afterwards
---

::lead
In hard-surface modelling one move comes up again and again: draw a shape on a face and cut into the solid with it, or build out from it. The Cut tab turns that move into one command, `DrawCut`: click a face, draw the outline, give a depth, press Return. The cut stays live: the cutter is kept, and when you move it or change its size the cut follows. When you are happy, you fix it.
::

::learn In this chapter
- What the four buttons of the Cut tab do
- A first cut with `DrawCut`, and the same cut written on one line
- The seven modes: cut, join, intersect, slice, inset, knife, make
- Live cutters: changing them with `EditCutters` or simply moving them
- Fixing cuts with `ApplyCutters`, reusing a cutter with `ExtractCutter`
::

::hero cut/hero.png
What you can make by the end of the chapter: a row of vents and a round hole in the top, a plate pressed into the front, a boss on the side. Each is one `DrawCut`.
::

## Where the Cut tab is

::hero {lang}/cut_window.png frame
The main window while `DrawCut` runs: ((1)) the Cut tab; ((2)) its four buttons; ((3)) the DrawCut panel on the right; ((4)) the same options on the command line, to click or to type.
mark 722,11,22 1
mark 53,32,46 2
mark 1166,220,110 3
mark 640,692,48 4
::

::step {lang}/cut_tab.png frame
The Cut tab comes after Sketch. It has four buttons, and the Solid menu has the same four items:

- `DrawCut`: draw a cutter on a face, then cut, join, slice …
- `EditCutters`: change the selected cutters; their cuts follow
- `ApplyCutters`: fix the live cuts into the shape
- `ExtractCutter`: take a cut's cutter out to use again
::

## A first cut: a pocket in the top

::hero cut/pocket.png
A 120 × 80 × 50 block with a pocket in the middle of its top: 50 × 24, 12 deep, corners rounded. The red wireframe at its rim is the cutter.
::

::fig {lang}/diagram_cut_steps.svg
One cut in four steps: pick the face, draw the outline, give the depth, cut away. Red is what each step does; red dashes are what is taken away.
::

::step cut/box.png
Make a block first:

```
Box 0,0,0 120,80,0 50
```
::

::step {lang}/drawcut_panel.png frame natural=0.42
Select the block and click the first button of the Cut tab (or type `DrawCut`). The DrawCut panel opens on the right: ((1)) what to do now; ((2)) the mode, Cut unless you change it; ((3)) the cutter's shape, a rectangle unless you change it.

Click the top face of the block: that click is the rectangle's first corner. Click the opposite corner and the outline is drawn.
mark 270,85,44 1
mark 80,385,40 2
mark 80,685,40 3
::

::step cut/pocket.png
Now the depth: type `12` and press Return. Return alone cuts right through.

The cutter waits there with the result showing, the new edges round the cut drawn in red. You can still change the mode or the shape in the panel; press [[Return]] when it is right.
::

::tip All on one line
Every step can be given as an option, so a cut can be made in one line without clicking:

```
DrawCut Face=top Center=0,0 Size=50,24 Depth=12 Corner=Round,4
```
`Face=` takes a face's name (`top`, `side.south`, `side.east` …); `Center=` is a place on that face, `0,0` being its middle.
::

::pair
cut/pocket.png | `Depth=12`: a pocket 12 deep
cut/through.png | `Depth=Through`: the same outline right through the block
::

## Seven modes

::hero {lang}/diagram_cut_modes.svg
One block, one cutter, seven ways to use it.
::

The mode can be changed at any time while drawing (the Mode row in the panel, or `Mode=` on the command line). The eight pictures below show the same 44 × 30 cutter on the top of the same block; only the mode changes:

::grid4
cut/box.png | The block as it was
cut/mode_cut.png | `Cut`: block minus cutter
cut/mode_join.png | `Join`: block plus cutter
cut/mode_intersect.png | `Intersect`: only where the two overlap
cut/mode_slice.png | `Slice`: the piece cut off becomes an object of its own (lifted a little here)
cut/mode_inset.png | `Inset`: a plate pressed in, with a gap round it
cut/mode_knife.png | `Knife`: lines scored on the face, the volume unchanged
cut/mode_make.png | `Make`: only the cutter is made (lifted a little); the block is untouched
::

::step
**Which mode when**

- Pockets, holes, vents: `Cut`.
- Bosses, ribs, button seats: `Join`. The cutter reaches a hair into the block by itself, so a block added flush to a face still joins into one solid.
- A panel to colour or move on its own: `Slice`.
- Sunk panels and lids: `Inset`; `Thickness=` sets how far it is pressed in.
- Panel lines only, for fillets or colours later: `Knife`.
- A cutter to use later: `Make`.
::

::tip Two more
The Mode row also has `Loop` (a groove all the way round where a plane meets the object) and `Gap` (a line splitting the object into two panels with a gap between). Later chapters cover them.
::

## Live cutters

::hero cut/live_3.png
Six vents with round ends. Their number, their shape and their place were all changed after cutting.
::

::step cut/live_1.png
Cut three slots first: one 8 × 44 cutter, repeated three times 16 apart with `Array=`:

```
DrawCut Face=top Center=-16,0 Size=8,44 Depth=10 Array=3,16,X
```

The cutter lives on the `Cutters` layer, and the block's modifier stack has gained a `Boolean` layer: the cut is worked out from the cutter each time, not fixed once.
::

::step cut/live_2.png
Select the cutter (click the red lines at a slot) and run `EditCutters` to make six slots with round ends, deeper:

```
EditCutters Array=6,14,X Corner=Round,4 Depth=16 Move=-19,0
```

The cutter is made again from the new values, and the slots in the block follow.
::

::step cut/live_3.png
The cutter can also simply be moved: `Move`, rotate, the gumball. Here it is moved 12 towards us and the slots go with it.

Undo, redo, saving and opening again all keep the cutter and its cut together.
::

::tip Turning a cut off for a while
`EditCutters Cut=Off` stops a cut working for now (the block looks uncut, the cutter stays); `Cut=On` brings it back. The Cutters list at the bottom of the DrawCut panel does the same.
::

## Fixing cuts, and reusing a cutter

::hero cut/applied.png
After `ApplyCutters`: the slots are part of the block now, the cutter is gone, and so are the red lines.
::

::step cut/applied.png
Select the block and run:

```
ApplyCutters DeleteCutters=Yes
```

The live cuts are baked into the block, which no longer follows the cutter. Without `DeleteCutters=Yes` the cutter stays on the `Cutters` layer for later.
::

::step cut/extract.png
A good cutter can be used elsewhere. Cut a hexagon into the top, select the block and run `ExtractCutter` to take that cut's cutter out; then cut the side with it:

```
DrawCut Shape=Polygon Sides=6 Face=top Center=-25,0 Radius=14 Depth=10
ExtractCutter
DrawCut Shape=Custom Curve=#<cutter id> Face=side.east Center=0,0 Depth=10
```

`Shape=Custom` takes the outline of the cutter taken out, so the cut in the side matches the one in the top exactly.
::

::ai Let an AI do it
An AI client runs the same command lines with `run_command`. It reads the face names with `list_faces`, then makes one cut per line; `modifiers op=cutters` lists every cutter and where it cuts. DrawCut's answer says which face was cut, how the volume changed, the names of the new faces (such as `cut1.floor`, `cut1.wall.n`) and the cutter's id.
::

::recap Recap
- Four buttons: `DrawCut` draws, `EditCutters` changes, `ApplyCutters` fixes, `ExtractCutter` takes out.
- One cut = face → outline → depth (Return cuts through) → Return. Every step is also a `Name=Value` option, so one line will do.
- Seven modes: `Cut` `Join` `Intersect` `Slice` `Inset` `Knife` `Make`.
- Cutters are live: move one or `EditCutters` it and the cut follows, until `ApplyCutters`.
::

**Try it**: make the block from the start of the chapter. Five lines are enough:

```
Box 0,0,0 120,80,0 50
DrawCut Face=top Center=-36,0 Size=7,44 Depth=12 Corner=Round,3.5 Array=5,11,X
DrawCut Shape=Circle Face=top Center=34,0 Radius=14 Depth=Through
DrawCut Mode=Inset Face=side.south Center=0,0 Size=96,26 Corner=Round,4 Depth=3 Thickness=2
DrawCut Mode=Join Face=side.east Center=0,0 Size=44,22 Corner=Round,6 Depth=6
```

Select the block before each `DrawCut` (the block only, not its cutters). Then try changing the vents to seven.
