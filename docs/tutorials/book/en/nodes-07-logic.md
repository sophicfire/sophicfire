---
book: Sophicfire Nodes
chapter: 7
title: Booleans and logic
kicker: Yes or No: what stays, what goes, and which way each thing takes
---

::lead
Chapter 5 used a condition to level off the high ground. Conditions can do much more: a list of Yes and No can decide which points stay, can build up complex regions, and can split a list into two streams treated differently. This chapter draws two circular regions on a field of points and, with comparisons, And, Or, Not, Cull Pattern, Dispatch and Choose, makes a disc, a crescent and two patterns.
::

::learn In this chapter
- Comparison: a Yes/No for every point
- Cull Pattern: keep only the Yes
- And, Or, Not: conditions combined
- Dispatch: Yes one way, No the other
- Choose: an index picks one of several inputs
::

::fig {lang}/nodes-07/diagram.svg
One field of points: first, inside circle A or not; then only those inside; then circle B taken away; last, each side drawn its own way.
::

## Comparison

::fig {lang}/nodes-07/compare.png
mark 447,44,25 1
mark 645,93,14 2
mark 1058,44,25 3
::
::step
Lay out 21 × 21 points (6 apart) and set a centre at `50,60,0`. ((1)) Distance measures each point's distance from the centre.

Smaller Than compares A and B: A gets the distances, ((2)) B the radius slider ra at 45. Points less than 45 away are inside this circle.

((3)) The panel lists Yes and No, one for each point. The node has a second output, Smaller or Equal, which counts points exactly on the edge as well.
::

## Keeping the Yes

::hero nodes-07/disc.png
Only the points inside the circle: a disc of points.
::

::fig {lang}/nodes-07/cull.png
mark 951,71,14 1
mark 951,93,14 2
::
::step
Cull Pattern takes ((1)) a list and ((2)) a pattern: items where the pattern says Yes stay, items where it says No go.

The list is the grid points (flattened), the pattern the comparison. Of the 441 points, only those inside the circle are left. With the grid's own preview off, the viewport shows just the disc.
::

::tip A pattern can be short
A pattern shorter than its list repeats. A pattern of Yes, No keeps every other item; Yes, Yes, No drops every third. Chapter 11 uses this.
::

## And, Or, Not

::hero nodes-07/crescent.png
Points inside circle A and not inside circle B: a crescent.
::

::fig {lang}/nodes-07/andnot.png
mark 499,127,25 1
mark 701,29,25 2
mark 904,29,25 3
mark 1035,62,14 4
::
::step
Add a second circle, centre `75,70,0`, radius 35, with its own distance and comparison: ((1)) inside circle B or not.

((2)) Not turns it round: not inside B. ((3)) And gives Yes only when both its inputs are Yes: inside A **and** not inside B.

((4)) Culled by this, the points left make a crescent.
::

::step
Another combination, another shape:

- Or instead of And, and no Not: inside A **or** inside B, the two circles merged;
- And without the Not: the lens where the two circles overlap;
- Exclusive Or: inside one circle only, with the overlap hollowed out.

These are the Boolean union, intersection and difference of modelling, applied to points.
::

## Dispatch: two streams

::hero nodes-07/dispatch_view.png
Rings on the points inside the circle, small squares on those outside.
::

::fig {lang}/nodes-07/dispatch.png
mark 630,62,14 1
mark 772,47,14 2
mark 772,62,14 3
::
::step
Culling throws the No items away; Dispatch keeps them and sends them out by another door: items where ((1)) the pattern is Yes leave by ((2)) A, the No items by ((3)) B.

Stream A goes to XY planes and circles of radius 2.6; stream B to XY planes and 1.6 × 1.6 rectangles. One field, split by a condition into two patterns.
::

## Choose: one by index

::fig {lang}/nodes-07/choose.png
mark 142,44,25 1
mark 951,93,14 2
mark 1166,71,14 3
::
::step
Choose has the inputs A, B, C and D and ((1)) takes the one its Index names: 0 takes A, 1 takes B, 2 takes C.

Here ((2)) A, B and C get a circle, a square and a hexagon; with the index slider at 1, ((3)) the result is the square. Drag the slider and the shape switches between the three, while whatever comes after stays as it is.
::

::tip Choose works item by item
Give Index a list and Choose picks item by item: the first item by the first index, the second by the second, and so on. That way every point of a field can choose a shape of its own.
::

::ai Let an AI do it
Conditions let a graph make decisions. When an AI client builds one, `nodes op=data name=ina` reads back the Yes/No list; counting the Yes items tells it whether the region is right. `nodes op=watch` keeps an eye on one port, so the count can be seen changing while a slider moves.
::

::recap Recap
- A comparison gives each item a Yes or No.
- Cull Pattern keeps the Yes; a short pattern repeats.
- And, Or, Not and Exclusive Or combine conditions: union, intersection and difference on points.
- Dispatch sends Yes and No out by two doors, to be treated differently.
- Choose takes one of A, B, C or D by index, item by item if need be.
::

**Try it**: in the dispatch graph, replace Smaller Than with a test of whether a point's X is larger than 60 (Deconstruct Point and Larger Than), so the left half gets rings and the right half squares.

Next chapter: Curves.
