---
book: Sophicfire Nodes
chapter: 9
title: What a list is, and how lists match
kicker: A row of things in one wire, and how they pair up item by item
---

::lead
By now nearly every graph has had lists in it: lists of numbers, of points, of circles. This chapter is about lists themselves: items are counted from 0, and one can be picked by its index; when two lists of different lengths go into one node, this is how they pair; this is what to do when every item should meet every other; and this is why some nodes run many times and others only once.
::

::learn In this chapter
- Indices count from 0; picking an item by index
- Two lists of the same length: item against item
- Two lists of different lengths: the shorter repeats its last item
- Cross Reference: every item against every item
- Inputs that take the whole list: the node runs once
::

::fig {lang}/nodes-09/diagram.svg
Three ways to pair 8 points with 5: item by item (the shorter repeating its last), every with every, and a ladder when the counts match; on the right, a whole list handed to one node.
::

## Indices and items

::hero nodes-09/item.png
A row of 8 points, with a circle on the one at index 3.
::

::fig {lang}/nodes-09/list.png
mark 600,35,25 1
mark 514,390,14 2
mark 600,134,25 3
::
::step
A Series gives 8 Xs for a row of 8 points. ((1)) List Length counts 8 items.

List Item takes one item by ((2)) its Index. Indices start at **0**: the first item is 0 and the last 7. With the slider at 3 it takes the fourth point, and a small circle is drawn on it.

((3)) The numbers down the left of the panel are the indices. An index past the end wraps round: 8 is the first item again, and −1 the last.
::

## Item against item

::hero nodes-09/longest_view.png
8 points above, 5 below, joined by 8 lines: the last point below takes 4 of them.
::

::fig {lang}/nodes-09/longest.png
mark 866,95,14 1
mark 866,125,14 2
mark 949,160,22 3
::
::step
A Line's ((1)) Start gets the 8 upper points and ((2)) its End the 5 lower ones. The node pairs them item by item: item 0 with item 0, 1 with 1, and so on. When the lower list runs out, **its last item is used again**, so there are 8 lines.

((3)) The node's border turns orange and a warning appears under it (cut short when long; the status bar at the foot of the node editor gives all of it). It says: Start has 8 items and End has 5, paired item by item, the shorter repeating its last. If you meant every item against all the others, it tells you how.
::

::tip One against many is the usual case
A list against a single item (chapter 4's 169 points against one attractor) is the shorter-repeats rule at its simplest: the single item is used again and again. That case gives no warning.
::

## Every item against every item

::hero nodes-09/cross_view.png
8 × 5 = 40 lines: every upper point joined to every lower point.
::

::fig {lang}/nodes-09/cross.png
mark 645,71,14 1
mark 860,71,14 2
mark 645,116,14 3
::
::step
Cross Reference rearranges ((1)) its two lists A and B so that every item meets every item of the other: ((2)) the A and B coming out have 40 items each, which, paired item by item into a Line, make 40 lines.

((3)) Its Mode is Holistic (all against all) by default. Chapter 13 shows another way, grafting one list into a tree, which does the same and is more common in larger graphs.
::

## Matching counts: a ladder

::hero nodes-09/ladder_view.png
Two curves each divided into 16, the matching points joined: a ladder.
::

::fig {lang}/nodes-09/ladder.png
mark 142,588,25 1
mark 951,71,14 2
mark 951,93,14 3
::
::step
Two curves through points are ((1)) divided by the same slider into 16 parts, 17 points each. ((2)) One side's points are the Start and ((3)) the other's the End; item by item they match one to one, and 17 rungs are drawn.

Making both lists the same length is the simplest way to get pairing just right. Here both counts come from one slider, so they always change together.
::

## Inputs that take the whole list

::fig {lang}/nodes-09/whole.png
mark 645,71,14 1
mark 708,119,22 2
mark 1058,44,25 3
::
::step
Some inputs take a whole list. ((1)) Polyline's Points is one: all 8 points go in at once, ((2)) the node runs once and gives 1 polyline. ((3)) The Curve Length after it has 1 item too.

How to tell? Rest the pointer on the input: its tip says **Takes the whole list at once**. Curve through Points, a Loft's Curves and Bounds' Numbers are all like this.
::

::tip Read the result count
Every node's footer says how many results it has. When the count is not what you expect, the pairing is nearly always why: one-to-one has become one-to-many, or something meant to run once has run many times.
::

::ai Let an AI do it
Pairing is where graphs go wrong most often. After `nodes op=build`, an AI client looks at `nodes op=problems` first: lists of different lengths show up as warnings, with the two counts in the reason. Then `nodes op=data` shows whether the results have as many items as expected.
::

::recap Recap
- Indices start at 0; List Item picks by index and wraps round past the end.
- Two lists in one node pair item by item; the shorter repeats its last, with a warning.
- Cross Reference pairs every item with every item.
- Lists of the same length pair exactly one to one.
- An input that takes the whole list makes the node run once.
::

**Try it**: in the ladder graph, divide one curve into 8 and leave the other at 16. See how the rungs join and what the warning says; then find a way to make them match one to one again.

Next chapter: Making lists and seeing them.
