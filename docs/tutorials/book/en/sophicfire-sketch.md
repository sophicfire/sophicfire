---
book: Sophicfire Guide
chapter: 14
title: Sketch: faces first
kicker: Draw a face and push it into a block; split a face with a line, lift the line, and you have a roof
---

::lead
Sketch is a way of modelling that starts from faces. Draw a rectangle on the ground and it is a face; push the face up and it is a block; draw a line on one of the block's faces and the line splits it in two, each part ready to be pushed, moved or painted on its own. It suits the early, quick part of a design: a house, a piece of furniture, a massing study. Whenever you need to, you turn a Sketch object into an ordinary polysurface and carry on with the NURBS tools.
::

::learn In this chapter
- The groups of buttons on the Sketch tab, and Sketch mode's one-key shortcuts
- Draw a face, push it: from a rectangle to a block
- Lines split faces: move one edge and you have a pitched roof
- Holes with `SketchHole`, an offset pushed in with `SketchOffset`
- Painting faces, and the Sketch display
- The building tools: walls, windows, doors, roofs
::

::hero sketch/hero.png
The small house of the last section: a ring of 200 mm walls, two windows and a door, a gable roof hanging 500 past the walls. Seven commands in all.
::

## The Sketch tab and Sketch mode

::hero {lang}/sketch_window.png frame
The main window with Sketch mode on, while a rectangle is being drawn. The view has switched to the Sketch display: a light ground, faces in flat colour, edges as dark lines.
::

::step {lang}/sketch_tab.png frame
The Sketch tab's buttons come in groups, left to right:

- ((1)) draw: line, rectangle, circle, polygon, arc;
- ((2)) change: push/pull, move, rotate, offset, follow me, eraser, cut, hole;
- ((3)) organise: group, component, explode, edit group, paint;
- ((4)) convert: to a polysurface, back from a polysurface, to SubD;
- ((5)) display: the Sketch display, axonometric / perspective, shadows, the Sketch mode switch;
- ((6)) the last buttons each open a group of tools: setting out, extrude along, point and edge edits, arrays, walls, stairs, windows and doors, roofs.
mark 103,50,22 1
mark 354,50,22 2
mark 605,50,22 3
mark 760,50,22 4
mark 896,50,22 5
mark 1128,50,22 6
::

::step
**Sketch mode**: click the Sketch switch in the status bar (or run `SketchMode`) and single letters start the tools, with nothing to type:

- [[L]] line, [[R]] rectangle, [[C]] circle, [[G]] polygon, [[A]] arc
- [[P]] push/pull, [[M]] move, [[Q]] rotate, [[F]] offset
- [[E]] eraser, [[B]] paint, [[K]] cut, [[H]] hole
- [[Space]] ends the tool (back to selecting), [[I]] flips between axonometric and perspective

To type on the command line, press [[Tab]] first; after Enter the single keys are back. While the mode is on, the active view shows the Sketch display; turning it off brings back the display it had.
::

## A first block: a face, pushed

::hero sketch/pull.png
An 8 × 6 m rectangle pushed up 3 m.
::

::step sketch/rect.png
Run `SketchRectangle`, click one corner, then the opposite corner (or type `8000,6000`). `Pull=No` on the command line means it stops when the rectangle is drawn, leaving a face:

```
SketchRectangle Pull=No 0,0,0 8000,6000
```
::

::step sketch/pull.png
Run `SketchPushPull`, click the face and type `3000`, Enter: the face rises into a block 3 m high. Positive goes out, negative goes in; pushed in as far as the far side, it cuts through.

Enter alone uses the last distance, so a row of faces can be pushed to the same height one after another.
::

::tip All in one go
With `Pull=Yes` the rectangle goes straight on to ask for a height, so one line makes a block:

```
SketchRectangle Pull=Yes 0,0,0 8000,6000 3000
```
`Pull` is remembered for the next run.
::

## Lines split faces; one edge moved makes a roof

::hero sketch/ridge.png
A line across the middle of the top, lifted 1.2 m: the two halves of the top become a pitched roof, and the end walls grow up with them.
::

::step sketch/line.png
A line drawn on a Sketch face splits that face. Draw one from the middle of one edge of the top to the middle of the opposite edge:

```
SketchLine 0,3000,3000 8000,3000,3000 Enter
```

The top is now two faces.
::

::step sketch/ridge.png
Run `SketchMove`, click the line (where you click is the point moved from: click its middle), then type `4000,3000,4200` and Enter.

The line rises 1.2 m and every face joined to it tilts with it: the two halves of the top become the roof, and the end faces become five-sided gables. Moving a point, an edge or a face in Sketch always works like this: the faces joined to it follow.
::

## Holes, an offset, pushed in

::hero sketch/offset.png
A door opening and two window openings in the front, and the east gable offset by a band and pushed in 300, leaving a frame.
::

::step sketch/door.png
`SketchHole` cuts a rectangular hole into a face: click a corner, click the opposite corner, give a depth. The door starts at the ground:

- first corner on the bottom edge of the front (`3200,0,0`);
- opposite corner at `4800,0,2400`;
- depth `900`, making a porch 900 deep.

A depth past the far side cuts through, and so does typing `Through`.
::

::step sketch/windows.png
Two window openings the same way, 1500 × 1300 each, 250 deep.

Round a hole the face is still one face; the bottom of the hole is a new face; both can be pushed and pulled again.
::

::step sketch/offset.png
`SketchOffset`: click the east gable and type `600`. The face's outline is copied 600 inside it, splitting it into a band and an inner face. Then `SketchPushPull` on the inner face with `-300`: pushed in 300, it leaves a frame round it.
::

::tip Cut, follow, erase
- `SketchCut` cuts a block in two straight across a face; the other part becomes a Sketch object of its own.
- `SketchFollowMe` sweeps a face (a profile) along an edge or a loop of edges: eaves, skirting.
- `SketchEraser` erases an edge and the faces on either side merge; with [[Shift]] it hides the edge instead, with [[Ctrl]] it softens it (the same key on the Mac and on Windows).
::

## Paint, and the Sketch display

::pair
sketch/house_pen.png | The Pen display: lines only
sketch/house_sketch.png | The Sketch display: faces in colour on a light ground
::

::step
`SketchPaint` paints one face at a time; `Color=` picks a swatch: `Brick`, `Ochre`, `GreyBlue`, `Sand`, `Stone` …

```
SketchPaint Color=Brick
```

Option-click (Alt) a face to take its colour; Shift-click changes every joined face of that colour at once. Painted faces keep their colour when they are pushed or cut.

The Sketch display button switches the active view to the Sketch display; the axonometric button beside it ([[I]] in Sketch mode) flips between axonometric and perspective from the same place.
::

## The building tools: walls, windows, doors, roofs

::hero sketch/openings.png
A closed line becomes a ring of walls; a click on a wall makes a window or a door. The roof is the last step of this section.
::

::step sketch/walls.png
Draw the outline of the house first, select it, then make the walls. `Align=Left` grows the wall on the left of the line as you walk along it (for an outline drawn anticlockwise, that is the inside):

```
Polyline 0,0,0 8000,0,0 8000,6000,0 0,6000,0 0,0,0
SketchWall Align=Left Thickness=200 Height=3000 Enter
```
::

::step sketch/openings.png
`SketchWindow` cuts an opening where you click on a wall and puts a frame in it; `Left=` is the distance from the wall face's left end, `Sill=` the height of the sill:

```
SketchWindow Width=1500 Height=1400 Sill=900 Left=1000
SketchDoor Width=1000 Height=2200 Left=3500
```

After each, click on the outside of the south wall and press Enter. Windows and doors belong to their wall: push or move the wall and they go with it.
::

::step sketch/hero.png
A roof wants a level loop of lines or a level face. Draw a loop at the height of the wall tops and select it:

```
Polyline 0,0,3000 8000,0,3000 8000,6000,3000 0,6000,3000 0,0,3000
SketchRoof Type=Gable Pitch=40 Overhang=500 Enter
```

`Type=` also takes `Hip`, `Shed`, `HipAndGable`, `Mansard` and more. The same groups of tools hold stairs (`SketchStair`), rafters, glazing bars and louvres.
::

::tip Into an ordinary solid
Sketch objects work because lines split faces and joined faces move together. For fillets or Booleans, select the object and run `SketchToPolysurface`: it becomes an ordinary polysurface. `SketchFromPolysurface` turns a polysurface of flat faces back into a Sketch object. Something that should not stick to what it touches: make it a group first (`SketchMakeGroup`).
::

::ai Letting AI do it
An AI client runs the same commands with `run_command`; where a face or an edge is to be clicked, it gives a point on it with `send_input click=[x,y,z]`, just like the coordinates in this chapter's steps. `describe_command SketchWindow` lists every option with an example that runs as it is. Once the object is turned into a polysurface with `SketchToPolysurface`, `list_faces` finds its faces by name and `push_face` pushes them.
::

::recap Recap
- Draw a face, then push it into a block with `SketchPushPull`; `SketchRectangle Pull=Yes` does both.
- A line drawn on a face splits it; moving a point, edge or face carries the joined faces with it.
- `SketchHole` cuts holes, `SketchOffset` makes a band to push, `SketchPaint` paints.
- Walls, windows, doors and roofs are one command each; windows and doors stay with their wall.
- `SketchToPolysurface` when the NURBS tools are next.
::

**Try it**: a 6 × 4 m shed, the same moves with other numbers:

```
SketchRectangle Pull=Yes 0,0,0 6000,4000 2500
SketchLine 0,2000,2500 6000,2000,2500 Enter
```

Then `SketchMove` the line to `3000,2000,4000` to lift it 1500, and finish with a `SketchHole` door 1000 × 2100 in the front, `600` deep. Lift the ridge higher and watch the gables follow.
