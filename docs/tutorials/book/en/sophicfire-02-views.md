---
book: Sophicfire Guide
chapter: 2
title: Views, construction planes and snaps
kicker: Looking at the model from the right side, and putting points exactly where you mean
---

::lead
Modelling is half looking. This chapter is about the four viewports and how to move, set and lay them out; about display modes, which change how things are drawn; about the construction plane, the flat sheet every click lands on; and about the two ways of putting a point exactly: typing coordinates, and snapping to something that is already there.
::

::learn In this chapter
- The four viewports, and the Set View and Viewport Layout tabs
- Display modes: Wireframe, Shaded, Technical, Pen and the others
- Construction planes: drawing on a wall instead of the floor
- Coordinates: absolute, relative (`r`) and polar (`<`)
- Object snaps, Ortho and Grid Snap
::

::hero sf02/table.png
The model of this chapter: a small table, 80 × 50 and 40 high, four legs and a top.
::

The table is five boxes. The legs are one box copied into a 2 × 2 array (chapter 9 explains `Array`):

```
Box 5,5,0 10,10,0 36
SelLast
Array 2 2 1 65 35 Enter
Box 0,0,36 80,50,36 4
```

## Four views

::hero {lang}/sf02/window4.png frame
((1)) Top looks down; ((2)) Perspective looks from a corner and is the one you turn; ((3)) Front looks along +Y; ((4)) Right looks along −X. The view whose name is highlighted is the active one: the one the next command and the Set View buttons act on.
mark 94,54,17 1
mark 593,54,17 2
mark 94,326,17 3
mark 593,326,17 4
::

Click inside a viewport to make it active. A point clicked in Top has its height on the construction plane, so the parallel views are the place for exact drawing, and Perspective is the place for checking the result.

::fig {lang}/sf02/tab_setview.png frame
((1)) The Set View tab: ((2)) `ZoomExtents`, fit everything into the active view; ((3)) the top view; ((4)) the perspective view; ((5)) `NamedView`, save the current camera under a name and come back to it later.
mark 200,40,27 1
mark 146,74,24 2
mark 386,74,24 3
mark 625,74,24 4
mark 665,74,24 5
::

::fig {lang}/sf02/tab_layout.png frame
((1)) The Viewport Layout tab: ((2)) `4View`, the four views back; ((3)) `MaxViewport`, the active view on its own, filling the window (double-clicking a view's name does the same).
mark 643,49,41 1
mark 39,99,35 2
mark 98,99,35 3
::

`SetView` turns the active view to one of the standard directions:

```
SetView Top
SetView Perspective
```

## Display modes

::fig {lang}/sf02/tab_display.png frame
((1)) The Display tab: ((2)) Wireframe; ((3)) Shaded; ((4)) Technical; ((5)) Pen. A mode applies to the active view only, so Top can stay in Wireframe while Perspective is Shaded. The ▾ by a view's name lists every mode as well.
mark 361,46,36 1
mark 35,91,31 2
mark 88,91,31 3
mark 458,91,31 4
mark 511,91,31 5
::

::grid4
sf02/mode_wireframe.png | Wireframe: every edge and the surfaces' lines, nothing hides anything
sf02/mode_shaded.png | Shaded: grey surfaces, for judging form
sf02/mode_technical.png | Technical: outlines and edges, hidden lines removed
sf02/mode_pen.png | Pen: like Technical on white paper; this book uses it
::

::grid4
sf02/mode_ghosted.png | Ghosted: shaded and see-through
sf02/mode_xray.png | X-Ray: shaded, with hidden edges drawn through
sf02/mode_arctic.png | Arctic: all white with soft shadow
sf02/mode_artistic.png | Artistic: pencil lines on paper
::

## Construction planes

Every click in a view lands on that view's **construction plane** (CPlane). In Top it is the ground, the XY plane; in Front it is the XZ plane. To draw on a slanted face or on a wall, move the construction plane there first.

::fig {lang}/sf02/tab_cplanes.png frame
((1)) The CPlanes tab: ((2)) a new origin; ((3)) standing vertical, set by two points along its bottom edge; ((4)) through three points; ((5)) back to the world's top plane.
mark 158,45,35 1
mark 33,88,30 2
mark 339,88,30 3
mark 389,88,30 4
mark 898,88,30 5
::

::step sf02/cplane_vertical.png
Stand a construction plane up along the back edge of the table top, draw on it, then put the plane back:

```
CPlane Vertical 0,50,40 80,50,40
Rectangle 10,0 70,30
Circle 40,15 10
CPlane World Top
```

The rectangle and the circle were given 2-D points (`10,0`, `40,15`), so they lie on the vertical plane: a board standing on the back of the table.
::

## Coordinates

::fig {lang}/sf02/diagram_coords.svg
Three ways of writing the next point. Black dashes are the lines already drawn, red is the one being drawn.
::

- **Absolute** `x,y,z`: measured from the origin. `60,0` is 60 along X.
- **Relative** `r` (or `@`) in front: measured from the last point. `r0,30` is 30 further along Y.
- **Polar** `distance<angle`: a length and an angle from the X axis, usually relative: `r20<135` is 20 long, up and to the left.

::step sf02/coords.png
One `Polyline` uses all three:
::

```
Polyline 0,0,0 r60,0 r0,30 r-20,0 r20<135 Close
```

`Close` joins the last point back to the first.

## Snaps

::fig {lang}/sf02/diagram_snaps.svg
Object snaps pull the cursor to a definite place on what is already drawn. The red marks show where each one catches.
::

::fig {lang}/sf02/osnaps.png frame
The row above the command line holds the object snaps. Tick the ones you want: End (ends of curves and edges), Near, Point, Mid (middles), Cen (centres of circles and arcs), Int (crossings), Perp, Tan, Quad (a circle's quarter points), Knot, Vertex, OnCrv, OnSrf, Project. While a command waits for a point, move the cursor near something and the snap shows where the click will land.
::

::fig {lang}/sf02/status.png frame
In the status bar: **Grid Snap** keeps clicks on the grid; **Ortho** keeps each new point square to the last (hold [[Shift]] to switch it the other way for a moment); **Osnap** turns all the object snaps on or off at once.
::

::tip Snaps for one click
To use one snap only once, type its name while a command waits for a point: `End`, `Mid`, `Cen` … It applies to the next click only, whatever the ticks in the row are.
::

::ai Let an AI do it
An AI client does not click, so it never needs snaps: it types coordinates, and asks for exact places by name. `get_scene` gives every object's size and position; `list_edges` and `list_faces` give a solid's edges and faces with names such as `top` and `side.south|top`. `set_camera` and `screenshot` let it look from any side before and after each step.
::

::recap Recap
- Four views: Top, Front and Right for drawing exactly, Perspective for looking. `MaxViewport` or a double-click on the name fills the window with one.
- Display modes are per view. Shaded for form, Technical or Pen for lines.
- Clicks land on the construction plane. `CPlane` moves it; `CPlane World Top` puts it back.
- Points: `x,y,z`, `r` for relative, `<` for an angle. Snaps catch ends, middles, centres and crossings.
::

**Try it**: build the table, then stand a construction plane on the front of it (`CPlane Vertical 0,0,0 80,0,0`) and draw a drawer front under the top: a rectangle from `15,25` to `65,35` with a circle of radius 2 at `40,30` for a knob. Look at it in Pen and in Shaded.
