---
book: Sophicfire Guide
chapter: 11
title: Dimensions, annotation and layouts
kicker: From a model to a drawing: dimensions, notes, hatches, flat views of a solid, and sheets to print
---

::lead
Sooner or later a model has to become a drawing: for a workshop, a client, a planning office. The Drafting tab has what that takes: dimensions that measure the model, text and leaders, hatches, `Make2D` to turn a solid into flat outlines, and layouts that arrange views on a sheet of paper. This chapter dimensions a flat plate, then draws a solid in four views.
::

::learn In this chapter
- Dimensions: `Dim`, `DimAligned`, `DimRadius`, `DimDiameter`, `DimAngle`
- Notes: `Text` and `Leader`
- `Hatch`: filling closed curves with a pattern
- `Make2D`: flat drawing curves of a solid
- Layouts: `NewLayout`, details and printing
::

::hero sf11/hatch.png
A plate with two holes, dimensioned, labelled and hatched, all drawn in the Top view.
::

## A plate to draw

::step sf11/plate.png
A plate 100 × 60 with two holes, drawn as curves in the Top view:

```
Rectangle 0,0,0 100,60,0
Circle 30,30,0 12
Circle 75,30,0 8
```
::

## Dimensions

::step sf11/dims.png
`Dim` takes two points to measure between, then a third for where the dimension line goes:

```
Dim 0,0,0 100,0,0 50,-15,0
Dim 100,0,0 100,60,0 115,30,0
Dim 0,30,0 30,30,0 15,70,0
```

The first gives the length, the second the width, the third places the big hole's centre 30 from the edge. With object snaps on (chapter 2), the points catch the corners and the circle's centre.
::

`Dim` measures along X or Y, whichever is nearer the direction of the two points. `DimAligned` measures along the slant between them, and `DimAngle` measures the angle between two lines.

A wall is dimensioned the same way in Perspective: snap to two of its corners, then pull the line above the wall or beside it, and the dimension stands in the wall's plane. A level edge above the ground stands when pulled up and goes out level when pulled aside. Two points on the ground lie flat; Tab changes one to the other. The lines of dimensions already there can be snapped to: put the next one at an end of the first, and the two line up.

A dimension can be changed after it is placed: select it, run `PointsOn`, and drag a point it measures, an end of its line or its number; the value follows.

## Radius, notes and hatches

::step sf11/notes.png
`DimRadius` asks for a circle or an arc, then a point for the label: click the small hole, then click beside it. `Leader` draws an arrow through points, then asks for its text:
::

```
DimRadius
Leader 30,42,0 45,55,0 60,55,0 Enter
Hole 24
```

`DimDiameter` works like `DimRadius` and gives the diameter. `Text` puts a line of text at a point: `Text 0,70,0 Plate 01`.

::step sf11/hatch.png
Select the rectangle and the two circles and run `Hatch`. The curves inside the outer one become holes in the hatch:
::

```
Hatch Pattern=Hatch1 Scale=20 Enter
```

`Pattern` picks the pattern (solid fill, lines, grids and more), `Scale` its spacing, `Rotation` its angle.

The size of text, arrows and the number of decimals come from the annotation style. `EditAnnotationStyles` (or the Annotation Styles panel) changes them for every dimension that uses the style at once.

## Flat views of a solid

::fig {lang}/sf11/diagram_make2d.svg
`Make2D` looks at a solid from one or more directions and draws what it sees as flat curves, ready to dimension.
::

::step sf11/make2d.png
The bracket of chapter 6, without its fillets, drawn in four views:
::

```
Polyline 0,0,0 60,0,0 60,0,8 8,0,8 8,0,40 0,0,40 Close
SelLast
ExtrudeCrv Solid=Yes DeleteInput=Yes 40
SelAll
Make2D View=FourViews HiddenLines=No Enter
```

`View=CurrentView` draws from the active view only (turn it first with `SetView`); `FourViews` draws top, front, right and a perspective, laid out together. `HiddenLines=Yes` adds the hidden edges, dashed, on a layer of their own. The curves go on Make2D layers, beside the model.

## Layouts

A layout is a sheet of paper (A4, A3 …) with windows onto the model called **details**. `NewLayout` asks for a name, a paper size and how many details to start with, and opens the new sheet; the tabs below the viewports switch between the model and the sheets. Double-click inside a detail to work in it (pan, zoom, set its scale), and double-click outside to return to the sheet. Text and a title block drawn on the sheet itself belong to that sheet only. `Print` prints the sheet or saves it as a PDF.

::fig {lang}/sf11/tab.png frame
((1)) The Drafting tab: ((2)) `Dim`; ((3)) `DimRadius`; ((4)) `Text`; ((5)) `Leader`; ((6)) `Hatch`; ((7)) `Make2D`; ((8)) a new layout with four details.
mark 1130,35,19 1
mark 158,59,17 2
mark 325,59,17 3
mark 381,59,17 4
mark 437,59,17 5
mark 521,59,17 6
mark 744,59,17 7
mark 18,59,17 8
::

::tip Dimension last
A dimension measures between its own two points; it is not tied to the object it measured. If you move a hole afterwards, select the hole and its dimensions and move them together, or the numbers will be wrong. A dimension that is moved or stretched by itself recounts its number. So: settle the model first, then dimension it.
::

::ai Let an AI do it
An AI client draws dimensions with the same lines (`Dim 0,0,0 100,0,0 50,-15,0`), reading the points from `get_scene` and `list_edges`. `drawings` sets up whole sheets: views, scales and a title block in one call. Before `Make2D` it turns the view with `SetView`, since the drawing is taken from the active view.
::

::recap Recap
- `Dim` measures between two points; `DimAligned`, `DimRadius`, `DimDiameter` and `DimAngle` cover the rest.
- `Text` and `Leader` label, `Hatch` fills closed curves.
- `Make2D` turns a solid into flat outlines from one or four views.
- `NewLayout` makes a sheet with details; `Print` prints it or saves a PDF.
::

**Try it**: draw the plate of this chapter and dimension the small hole's position from the right edge and from the bottom edge. Give it a `DimDiameter` instead of a radius, add a `Text` line with the plate's name under it, and hatch the plate with `Rotation=45`.
