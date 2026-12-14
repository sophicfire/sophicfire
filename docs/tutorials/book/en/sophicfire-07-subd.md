---
book: Sophicfire Guide
chapter: 7
title: SubD
kicker: A coarse cage of faces drawn as a smooth surface: pull faces out, crease edges, mirror halves, then turn it into NURBS
---

::lead
SubD is a different way of shaping. You work on a coarse cage of a few faces, and Sophicfire draws the smooth surface that the cage pulls into shape. Pull a face out and the surface swells smoothly after it; there are no surfaces to fit together and no seams to fillet. When the form is right, `ToNURBS` turns it into an ordinary polysurface for the solid tools.
::

::learn In this chapter
- SubD primitives: `SubDBox`, `SubDSphere`, `SubDCylinder`
- Picking faces, edges and points of a SubD
- `ExtrudeSubD` to pull faces out, `Crease` to keep edges sharp
- Box mode and smooth mode: `SubDDisplayToggle`
- Symmetry with `Reflect`, and `ToNURBS`
::

::hero sf07/step_4.png
This chapter's shape: a SubD box with its middle pulled up twice and a creased bottom edge, a knob in four steps.
::

::fig {lang}/sf07/diagram_subd.svg
The cage is what you edit (black dashes), the smooth surface is what you get. Pulling a face (red) moves the surface round it.
::

## SubD primitives

::step sf07/primitives.png
A SubD box, a sphere and a cylinder:
::

```
SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 30,30,0 30
SubDSphere Type=QuadSphere 60,15,15 15
SubDCylinder Caps=Yes 100,15,0 15 30
```

They are asked for like their NURBS cousins (corners and height, centre and radius). `XFaces`, `YFaces` and `ZFaces` set how many faces the box has along each side: more faces, more places to pull, but a heavier cage. Start with as few as the shape needs.

## Pull a face, crease an edge

To pick parts of a SubD by hand, click Point, Edge or Face at the left end of the status bar (or press [[1]], [[2]], [[3]]): clicks and boxes then pick that kind of part, and [[0]] goes back to whole objects. Without switching, [[Cmd]]+[[Shift]]+click picks the face, edge or point under the cursor, and [[Cmd]]+[[Shift]]+drag the parts inside a box. In this chapter the parts are picked by typing a region, so the steps can be repeated exactly.

::step sf07/step_1.png
A SubD box with three faces along each side of its top:
::

```
SubDBox XFaces=3 YFaces=3 ZFaces=2 0,0,0 60,60,0 30
```

::step sf07/step_2.png
Pick the middle face of the top and pull it up 20:
::

```
SelSubDRegion Kind=Faces Box=19,19,29,41,41,31
ExtrudeSubD 20
```

`SelSubDRegion` picks the faces whose centres lie in the box between two corners (here a thin box round the top's middle). `ExtrudeSubD` pushes the picked faces along their normal and adds the faces round the side.

::step sf07/step_3.png
Pick the new top face and pull it again, 12 this time:
::

```
SelSubDRegion Kind=Faces Box=19,19,49,41,41,51
ExtrudeSubD 12
```

::step sf07/step_4.png
Pick the edges of the bottom (the box from `-1,-1,-1` to `61,61,1` takes all of them) and crease them:
::

```
SelSubDRegion Kind=Edges Box=-1,-1,-1,61,61,1
Crease
```

A creased edge stays sharp while everything round it stays smooth. `RemoveCrease` makes it smooth again.

::step sf07/boxmode.png
`SubDDisplayToggle` (or [[Tab]] on an empty command line) switches the selected SubD between smooth and box mode. In box mode you see the cage itself, which is often easier for picking.
::

## Cut, inset, bevel

::pair
sf07/inset.png | `Inset`: the four top faces drawn in, with a ring of faces round them
sf07/bevel_vertex.png | `BevelVertex`: one corner point cut off and replaced by a small face
::

```
SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 60,60,0 40
SelSubDRegion Kind=Faces Box=-1,-1,39,61,61,41
Inset 10
```

```
SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 60,60,0 40
SelSubDRegion Kind=Vertices Box=59,-1,39,61,1,41
BevelVertex Segments=1 14
```

These tools are easiest by hand. With no number typed, the width follows the mouse and a click accepts it:

- `Inset` ([[I]] with SubD faces picked): move the mouse inwards and the ring widens. The inner faces stay picked, so [[E]] can extrude them next into a recess or a boss.
- `Bevel` and `BevelVertex`: the farther the mouse is from the picked edge or point, the wider the cut. `BevelVertex` takes points only, a mesh's too.
- `Knife` ([[K]]): click from place to place on nodes and structure lines, then Enter, and the cut becomes a new structure line. It works in smooth and in box mode; hold [[Option]] to put a point inside a face. On a very coarse cage the surface changes visibly with the cut, and the preview shows it first.

## Symmetry

::pair
sf07/reflect_1.png | A SubD box with an arm pulled out of one side
sf07/reflect_2.png | `Reflect X`: one side mirrored across the YZ plane
::

```
SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 30,40,0 30
SelSubDRegion Kind=Faces Box=29,19,14,31,41,31
ExtrudeSubD 25
SelAll
Reflect X
```

`Reflect` keeps the larger side, removes the other, and mirrors what is left across the plane. The two halves stay linked: change one side afterwards and the other follows. `RemoveSymmetry` breaks the link.

## From SubD to NURBS

::step sf07/tonurbs.png
`ToNURBS` turns a SubD into a NURBS polysurface. It is closed if the SubD was, so the solid tools of chapter 6 work on it:

```
ToNURBS Merge=Yes DeleteInput=Yes
```

`Merge=Yes` joins the result into as few faces as possible. `ToSubD` goes the other way, from a mesh or a polysurface to a SubD.
::

::fig {lang}/sf07/tab.png frame
((1)) The SubD Tools tab: ((2)) `SubDSphere`; ((3)) `SubDBox`; ((4)) `Reflect`; ((5)) `ExtrudeSubD`; ((6)) `ToNURBS`; ((7)) `SubDDisplayToggle`. The SubD page of the sidebar holds the same tools.
mark 774,34,17 1
mark 140,55,15 2
mark 214,55,15 3
mark 709,55,15 4
mark 783,55,15 5
mark 882,55,15 6
mark 931,55,15 7
::

::tip Few faces, even faces
A SubD shapes best when its cage is coarse and its faces are four-sided and about the same size. Add faces only where the form needs detail (`InsertEdgeloop` adds a ring of edges beside one you pick). A cage with many small faces is slow to change and tends to wobble.
::

::ai Let an AI do it
An AI client picks SubD parts with `SelSubDRegion` as this chapter does, or with `select_parts` by index, then runs `ExtrudeSubD`, `Crease` and the others. `get_object` reports the cage's faces and whether the SubD is closed; a `screenshot` in box mode shows the cage it is working on.
::

::recap Recap
- `SubDBox`, `SubDSphere`, `SubDCylinder` start a shape; `XFaces` and the like set the cage.
- [[Cmd]]+[[Shift]]+click picks faces, edges and points; `SelSubDRegion` picks them by a box typed in.
- `ExtrudeSubD` pulls faces, `Crease` sharpens edges, `Reflect` mirrors a half.
- `SubDDisplayToggle` shows the cage, `ToNURBS` makes a polysurface.
::

**Try it**: make a `SubDBox` with `XFaces=3 YFaces=1 ZFaces=1`, 90 × 30 × 20. Pull its two end faces out 15 each with `ExtrudeSubD`, crease the edges of the bottom, then turn it into NURBS. You have a soap bar with a flat base.
