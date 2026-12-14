---
book: Sophicfire Nodes
chapter: 10
title: Making lists and seeing them
kicker: Where lists come from, and how to see at a glance what is in them
---

::lead
The last chapter was about how lists pair up. This one steps back: how lists are made, and how to look at them once they are. There are four everyday ways to make a list (Series, Range, Random and splitting text) and four ways to see one (a panel, a footer's result count, numbers and order drawn in the viewport, and a value bubble pinned to a port). Two nodes that make a short list longer close the chapter.
::

::learn In this chapter
- Series, Range, Random and Split Text: four ways to make a list
- Random's seed: same seed, same list
- Point List and Point Order: seeing a list in the viewport
- Panels, result counts and value bubbles: seeing a list on the canvas
- Repeat List and Duplicate List
::

::fig {lang}/nodes-10/diagram.svg
Series is a start and a step; Range divides the stretch between two ends; Random stays the same while its seed does; the last picture joins points in their list order to show it.
::

## Four ways to make a list

::step {lang}/nodes-10/make.png
mark 190,59,44 1
mark 190,287,44 2
mark 46,642,25 3
mark 600,1153,44 4
Four nodes, each with a panel:

- ((1)) Series: Start 0, Step 5, Count 6 gives 0 to 25;
- ((2)) Range: 4 numbers from 0 to 1 gives 0, 0.333, 0.667, 1;
- ((3)) Random: 5 numbers between 0 and 100, Seed 7;
- ((4)) Split Text: the panel holds `3,1,4,1,5`, cut at the commas into five items.

Chapter 6 compared the first two. Split Text suits a row of numbers you already have: copy it from elsewhere, paste it into a panel, split it, and it is a list.
::

::tip The seed
Random does not change its numbers by itself: while the seed stays the same, so do the numbers, and the model can be made again exactly. For another set, change the seed. Two Random nodes with the same seed give the same numbers, so independent X, Y and Z need different seeds.
::

## Seeing a list in the viewport

::hero nodes-10/numbered.png
25 random points, each labelled with its index in the list.
::

::fig {lang}/nodes-10/random.png
mark 142,44,25 1
mark 340,139,14 2
mark 1058,44,25 3
::
::step
((1)) One count slider feeds three Random nodes, ((2)) seeded 1, 2 and 3, spanning a box 80 × 60 × 20. The three lists make 25 points.

((3)) Point List writes each point's index beside it in the viewport, at size 2.5. The indices of random points are all over the place (item 0 may be at the far right), which is exactly what you need to see.
::

::step nodes-10/order.png
Point Order shows the same thing another way: in list order, an arrow from each point to the next. A line jumping back and forth says the list is not sorted by position. Chapter 11 sorts it.
::

## Seeing a list on the canvas

::fig {lang}/nodes-10/seeing.png
mark 1091,34,25 1
mark 1091,164,25 2
mark 543,109,22 3
::
::step
The same graph with two more nodes after the points: ((1)) List Length gives 25, and ((2)) a panel lists the 25 points' coordinates one a line.

((3)) Each node's footer gives its result count as well: the Point node has 25 results. Three places, one number, each more direct than the last.
::

::fig {lang}/nodes-10/editor_watch.png
::
::step
One more way needs no extra node: right-click a port and choose Watch This Value. A bubble appears beside the port with its current value, and follows every recompute. Here it watches the X random numbers.

Drag the bubble aside, or click × to close it. While tuning a slider, watching a few key ports is far quicker than clicking from node to node.
::

## Making a short list longer

::fig {lang}/nodes-10/repeat.png
mark 456,125,14 1
mark 456,323,14 2
mark 456,353,14 3
::
::step
The panel holds three items: A, B, C.

((1)) Repeat List joins the list to itself again and again until it is 7 long: A B C A B C A.

((2)) Duplicate List copies the list 2 times. ((3)) With Keep Order on, the whole list follows itself: A B C A B C; with it off, each item is copied in place: A A B B C C.
::

::tip When to make a list longer
When two lists pair up, the shorter only repeats its last item (chapter 9). For the shorter list to **cycle** instead (three colours taking turns along a row of posts, say), first bring it up to length with Repeat List.
::

::ai Let an AI do it
An AI client cannot see the canvas but can look at lists the same ways: `nodes op=data name=pts` reads the points back, `nodes op=watch` watches a port. Anything random should always carry a written seed, so that building the same graph again gives exactly the same result.
::

::recap Recap
- Making lists: Series (a step), Range (two ends), Random (a seed), Split Text.
- The same seed gives the same random numbers; independent ones need different seeds.
- In the viewport: Point List writes indices, Point Order draws arrows.
- On the canvas: panels, footer result counts, value bubbles on ports.
- Repeat List fills to a length; Duplicate List copies the whole list or each item.
::

**Try it**: in the random points graph, give all three Random nodes the same seed. See how the 25 points line up, and work out why.

Next chapter: Managing and using lists.
