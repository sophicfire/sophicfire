---
book: Sophicfire Nodes
chapter: 4
title: Attractors: letting distance drive form
kicker: One point steers a whole field: the nearer, the bigger the change
---

::lead
The attractor is the best-known move in parametric design: a field of repeated things (holes, posts, panels) where each one's size or height depends on how far it is from a point. Move that point and the whole field follows. This chapter starts from a grid of points and builds holes and posts of varying height driven by an attractor, then swaps in a node that handles several attractors at once.
::

::learn In this chapter
- A field of points from Square Grid
- The distance from every point to the attractor
- Bounds and Remap: distances into the sizes you want
- The same numbers as radii and as heights
- The Attractor node, with several attractors at once
::

::fig {lang}/nodes-04/diagram.svg
An attractor in four steps: lay out the points, measure the distances, turn distance into size, turn distance into height.
::

## A field and an attractor

::hero nodes-04/grid_view.png
13 × 13 points, 10 apart; the point at the upper left is the attractor.
::

::step {lang}/nodes-04/grid.png
mark 60,165,10 1
mark 60,205,10 2
mark 250,418,18 3
Square Grid's ((1)) Size is the side of a cell, here 10; ((2)) it has 12 cells in X and 12 in Y, so 13 points a side and 169 in all.

((3)) A separate Point at `30,80,0` is the attractor.
::

## Measuring distances

::fig {lang}/nodes-04/distance.png
mark 456,95,14 1
mark 456,125,14 2
mark 1010,59,25 3
::
::step
Distance works out the distance between ((1)) A and ((2)) B. A gets the 169 grid points and B the one attractor: B has one item, so it is used again and again, and the result is 169 distances.

((3)) The panel lists them. Points beside the attractor are a few units away; the far corner is more than 100 away.

The wire into A is marked **flatten**. The grid's points come grouped by column; flattened, they become one plain list of 169. Grouping is chapter 13's subject.
::

::tip Distance is everything
Every attractor effect starts from this list of distances. Whether it ends up as a radius, a height, a colour or an angle, it is the same list moved into another range.
::

## Distance into size

::hero nodes-04/circles_view.png
The nearer the attractor, the smaller the circle; the further, the bigger.
::

::fig {lang}/nodes-04/circles.png
mark 600,35,25 1
mark 758,74,14 2
mark 758,111,14 3
mark 1002,74,14 4
::
::step
The distances run from 0 to over 100, far too big for radii. They need moving into a sensible range, say 0.8 to 4.8:

((1)) Bounds finds the smallest and largest of the distances. ((2)) Those go into Remap's Source_Start and Source End: the range the numbers are in. ((3)) Two sliders, small and big, go into Target_Start and Target End: the range they should be in.

Remap moves each distance into the new range in proportion: the nearest point gets 0.8, the furthest 4.8, and the rest in between.

((4)) The result is the Radius of a Circle on Plane, centred on XY planes at the grid points.
::

::step nodes-04/circles_moved.png
Move the attractor to `100,30,0` and the whole field changes at once: the small circles gather at the lower right. That is the point of an attractor: you change one point.
::

::step nodes-04/circles_inverted.png
Swap the two sliders' values (small 4.8, big 0.8) and the relation turns round: the circles near the attractor are now the biggest. A target range may run from big to small; Remap works in proportion all the same.
::

## Distance into height

::hero nodes-04/towers.png
The same numbers times 6 as heights: the circles are extruded into posts of different heights.
::

::fig {lang}/nodes-04/height.png
mark 773,108,25 1
mark 886,40,14 2
mark 1059,40,14 3
mark 1059,53,14 4
::
::step
Remap's result can do more than set radii. ((1)) A Multiplication by a slider k (6 here) ((2)) goes into the Factor of Unit Z, which gives a list of upward vectors, each its own length.

((3)) Extrude takes the circles as its Base and ((4)) these vectors as its Direction. Each circle is extruded by its own vector: the further from the attractor, the thicker and taller the post.
::

::tip One number, many uses
With one list of remapped numbers driving both radius and height, the two always move together. To have them vary independently, wire a second Remap from the distances, with a range of its own.
::

## Several attractors

::hero nodes-04/many_view.png
Three attractors; each circle follows the one nearest to it.
::

::step {lang}/nodes-04/many.png
mark 190,317,44 1
mark 456,323,25 2
mark 456,353,25 3
mark 744,262,25 4
The Attractor node rolls the steps above into one: for each point it gives a value that is Max at an attractor, falls to Min at the distance Range, and stays at Min beyond.

((1)) The attractors can be a list: the panel holds three points. Each grid point follows the nearest one. ((2)) Range, the reach of the effect, is on a slider. ((3)) Min is 0.6 and Max 4.8. ((4)) The output is the circles' radius as it is.

Note the direction is the reverse of before: this node gives **Max** at the attractor, so the circles near an attractor are the biggest.
::

::step
The Attractors input takes a whole list of points, curves or meshes, so a curve can be an attractor too: the circles swell along it, like a river through the field. The two other inputs, Wave and Phase, ripple the value within Range.
::

::ai Let an AI do it
An attractor is a known pattern: an AI client builds it with one `nodes op=build`, then only moves the attractor, as in `nodes op=set name=att port=X value=100`. To check the result makes sense, `nodes op=data name=rm` reads back every radius: the smallest and largest should be the two sliders' values.
::

::recap Recap
- An attractor starts from a list of distances: how far each point is from the attractor.
- Bounds and Remap move the distances into the range you want; a target range from big to small turns it round.
- The same list can be radius, height or anything else at once.
- The Attractor node does it in one step, handles several attractors, and takes curves as attractors too.
::

**Try it**: in the posts graph, add a second Remap so height and radius go opposite ways: the nearer the attractor, the thinner but taller the post.

Next chapter: Maths, expressions and conditions.
