---
book: Sophicfire Nodes
chapter: 11
title: Managing and using lists
kicker: Sort, shift, weave, cut and partition: putting a list in the shape you need
---

::lead
A list, once made, is not always in a useful order: random points jump about, two rows of points need offsetting by one before they can be joined diagonally, a long run of points needs cutting into parts before each can become a line. This chapter covers the nodes that manage lists: sorting, shifting, weaving, taking a stretch, taking every other item, dropping items by index, and cutting into parts of one size. Each comes with a small graph.
::

::learn In this chapter
- Sort List: ordering a list by a key
- Shift List: moving a list along, for diagonal lines
- Weave: taking from two lists in turn, for a zigzag
- Sub List, Cull Pattern and Cull Index: taking part of a list
- Partition to Tree: cutting a long list into parts of one size
::

::fig {lang}/nodes-11/diagram.svg
The same points managed four ways: sorted by distance from a corner, shifted by one, woven in turn, cut into parts.
::

## Sorting

::hero nodes-11/sorted.png
30 random points sorted by their distance from the origin, then joined in that order.
::

::fig {lang}/nodes-11/sort.png
mark 600,35,25 1
mark 758,56,14 2
mark 758,74,14 3
mark 1087,35,25 4
::
::step
Thirty random points; ((1)) first, each one's distance from the corner `0,0,0`.

Sort List sorts by ((2)) its Keys, and ((3)) its Values move with them. The keys are the distances and the values the points: with the distances in order from small to large, the points are in order from near the corner to far.

((4)) A Polyline joins the points in their new order: a line that starts at the corner and works its way outwards.
::

::step nodes-11/unsorted.png
Compare: the same 30 points joined unsorted are a tangle. Sorting changes no point at all, only their order.
::

::tip Any number can be a key
Sort by X for left to right, by Z for low to high, by the distance to a curve for near to far along it. If you can work out a number for each item, you can sort by it.
::

## Shifting

::hero nodes-11/shifted.png
Two curves of 15 points each; the second list shifted by one, so every rung leans over by one place.
::

::fig {lang}/nodes-11/shift.png
mark 758,74,14 1
mark 758,92,14 2
mark 1051,95,22 3
::
::step
Two curves divided into 14, 15 points each, joined as a ladder as in chapter 9. This time the second list goes through Shift List first: ((1)) with Shift 1, item 1 becomes item 0 and the whole list moves along one place.

((2)) Wrap is off, so the first item, shifted off the front, is not put back at the end and the second list has only 14 items. So ((3)) the Line warns: 15 against 14. With Wrap on, the second list keeps 15 items and the last rung joins back to the first point.

A Shift of −1 leans the other way.
::

## Weaving

::hero nodes-11/zigzag.png
Points taken from two lists in turn, A, B, A, B, joined into a zigzag.
::

::fig {lang}/nodes-11/weave.png
mark 758,56,14 1
mark 758,74,14 2
mark 1087,35,25 3
::
::step
Weave takes items from several lists in turn by ((1)) its Pattern. The pattern `0, 1` means one item from ((2)) A, then one from B, and again.

The two curves' points woven together and ((3)) joined by a Polyline zigzag back and forth between the curves. A pattern of `0, 0, 1` takes two from A for each one from B.
::

## Taking part of a list

::hero nodes-11/parts_view.png
21 points on a curve, with circles only on the four that are left.
::

::fig {lang}/nodes-11/parts.png
mark 524,27,25 1
mark 622,46,14 2
mark 774,46,14 3
::
::step
A curve divided into 20 gives 21 points. Three nodes in a relay:

((1)) Sub List takes the items from index 5 to 15, both ends included: 11 items.

((2)) Cull Pattern with the pattern Yes, No keeps every other one: 6 items.

((3)) Cull Index drops the items at indices 0 and 3: 4 items.

Each step works on the result of the one before, so its indices count in that result.
::

## Partitioning

::hero nodes-11/partition_view.png
60 points cut into parts of 6, each part joined into a line.
::

::fig {lang}/nodes-11/partition.png
mark 190,317,25 1
mark 744,95,14 2
mark 1010,59,25 3
::
::step
A 10 × 6 grid of points is flattened into a list of 60. Partition to Tree cuts it by ((1)) Size 6: ((2)) parts of 6, ten of them.

Each part is a branch of a tree, and ((3)) Polyline runs once per branch, so there are 10 lines. The grid comes column by column, 6 points a column, so each part is exactly one column.

Set the size to 4 and parts and columns no longer line up: the lines cross from one column into the next, and it is time to think about the points' order. Chapter 13 explains branches.
::

::ai Let an AI do it
Nodes that manage lists make no new geometry, they change only order and count, so data is the best check: `nodes op=data` reads back the counts before and after, to see the expected 11, 6 and 4. When lines come out jumbled, an AI client checks the order first and the pairing second.
::

::recap Recap
- Sort List sorts by keys, and the values follow; a key can be any number you can work out.
- Shift List moves a list along; without Wrap it loses items.
- Weave takes from several lists in turn by a pattern.
- Sub List takes a stretch (both ends included), Cull Pattern takes every so many, Cull Index drops given indices.
- Partition to Tree cuts a list into parts of one size, a branch each.
::

**Try it**: in the sorting graph, move the corner to `80,60,0`, then make the key the points' Y (with Deconstruct Point), and compare the two lines.

Next chapter: Surfaces.
