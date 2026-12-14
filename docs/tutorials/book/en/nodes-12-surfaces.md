---
book: Sophicfire Nodes
chapter: 12
title: Surfaces
kicker: Loft a surface, read it in U and V, stand posts on it and cut it into panels
---

::lead
A surface is a sheet with two directions: one called U, the other V. Any point on it can be found by a pair of numbers U and V, like longitude and latitude on a map. This chapter lofts a rolling surface through three curves, takes points and normals on it by U and V, divides the whole sheet into a grid and stands a field of posts on it, and finally cuts it into diamond panels.
::

::learn In this chapter
- Loft: a surface through several curves
- Evaluate Surface: the point, normal and frame at U, V
- Iso Curve: curves drawn out along U or V
- Divide Surface: a grid of points with their normals, plus an attractor
- Diamond Panels: a surface cut into cells
::

::fig {lang}/nodes-12/diagram.svg
Three curves lofted into a surface; a point and its normal found on it by U and V; a field of posts standing along the normals.
::

## Lofting

::hero nodes-12/loft_view.png
Three rolling curves lofted into one surface.
::

::step {lang}/nodes-12/loft.png
mark 190,59,44 1
mark 600,59,44 2
mark 866,95,25 3
((1)) Three panels hold three points each, ((2)) each threaded into a curve by Curve through Points: the front and back curves low, the middle one high.

((3)) All three curves go into the Curves input of Loft. This input takes the whole list, in the order the wires were made, and the loft runs from the first curve through the second to the third in that order.

Wire them in the wrong order and the surface folds over itself. When unsure, rest the pointer on the Curves input to see the order.
::

::tip Curve directions must agree too
A loft cares not only about the order of the curves but about each curve's own direction. Draw all three from left to right and the surface runs smoothly; if one runs the other way, the surface twists. Flip Curve turns it round.
::

## Reading a surface in U and V

::hero nodes-12/read_view.png
The point and normal at U 0.3, V 0.6, and nine iso curves drawn along U.
::

::step {lang}/nodes-12/read.png
mark 630,62,25 1
mark 772,62,25 2
mark 904,46,44 3
mark 630,174,25 4
Evaluate Surface gives the point at ((1)) U and V. Both run from 0 to 1, so 0.3 and 0.6 mean 30% of the way along U and 60% along V.

It also gives ((2)) the normal there (a vector 1 long, square to the surface) and a frame. ((3)) Set Length stretches the normal to 18 before a Vector Display draws it as an arrow, so it shows in the viewport.

((4)) Iso Curve draws a curve out of the surface at a parameter. With a Range of 9 numbers from 0 to 1 as the parameter, there are 9 evenly spaced iso curves; turn Along V on for the other direction.
::

## Posts on a surface

::hero nodes-12/posts_view.png
13 × 9 points on the surface, a thin post standing along the normal at each; the nearer the attractor, the longer the post.
::

::fig {lang}/nodes-12/posts.png
mark 418,41,14 1
mark 513,41,14 2
mark 869,27,25 3
mark 1138,27,25 4
::
::step
Divide Surface cuts the surface ((1)) into 12 along U and 8 along V, giving 13 × 9 points and ((2)) the normal at each.

The points' distances to an attractor go through ((3)) a Remap to 12 … 1: long near, short far. Line from Direction draws a line from each point along its normal at that length, and ((4)) Pipe makes each line a post of radius 0.6.

As the surface bends, so the posts lean: each stands square to the small patch of surface under it.
::

::tip Chapter 4 on a new base
This section is chapter 4's attractor, with the flat grid replaced by points on a surface and "up" replaced by "along the normal". Many flat recipes move onto a surface this way, through Evaluate Surface or Divide Surface.
::

## Panels

::hero nodes-12/panels_view.png
The same surface cut into diamond panels, U 10 and V 7.
::

::step {lang}/nodes-12/panels.png
mark 142,859,44 1
mark 951,116,25 2
mark 951,139,25 3
Diamond Panels divides the surface by ((1)) a U count and ((2)) a V count and draws a diamond in each cell. ((3)) Its Make input sets what it gives: outlines (0), surfaces (1) or meshes (2).

The same group has quad, triangle, staggered and hexagon panel nodes, all used the same way: a surface and two counts.
::

::ai Let an AI do it
Most things on a surface start from U and V. An AI client can `nodes op=data name=div` to read back the division points and normals and check there are (U+1) × (V+1) of them. To start from a surface already in the model, Pick from Model brings it into the graph for the same nodes.
::

::recap Recap
- Loft joins curves into a surface in the order they come; order and direction must agree.
- Evaluate Surface: the point, normal and frame at U, V (0 to 1).
- Iso Curve draws curves along U or V.
- Divide Surface gives (U+1) × (V+1) points with normals, for posts and the like.
- Diamond Panels and its neighbours cut a surface into cells.
::

**Try it**: in the posts graph, make the lines' direction Unit Z instead of the normals and compare the two sets of posts; then move the attractor to the far end of the surface.

Next chapter: Data trees.
