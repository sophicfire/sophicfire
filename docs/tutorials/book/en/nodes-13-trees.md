---
book: Sophicfire Nodes
chapter: 13
title: Data trees
kicker: A list in groups is a tree: a branch per group, each worked out on its own
---

::lead
So far most data has been a single list. Yet many things come in groups by nature: a grid of points in rows, the division points of several curves each belonging to its curve. Sophicfire groups data in **data trees**: each group is a **branch**, and each branch has a path, written `{0;0}`, `{0;1}` and so on. This chapter starts from a 5 × 4 grid of points and covers grafting, one run per branch, flipping, flattening, and how trees grow out of nodes by themselves.
::

::learn In this chapter
- Graft: each item in a branch of its own, one against all
- Seeing a tree: paths in a panel, double wires, Tree Statistics
- A node that takes the whole list runs once per branch
- Flip Matrix turns rows into columns; Flatten makes one list again
- Trees grow by themselves: divide several curves and get several branches
- How trees and lists pair up
::

::fig {lang}/nodes-13/diagram.svg
5 Xs and 4 Ys: without a graft, one row; with Y grafted, 4 branches of 5; a curve per branch; flipped, 5 branches of 4.
::

## Without a graft: one row

::hero nodes-13/plain_view.png
5 Xs against 4 Ys, item by item: only 5 points, in one slanting row.
::

::fig {lang}/nodes-13/plain.png
mark 190,59,25 1
mark 190,287,25 2
mark 539,191,22 3
::
::step
((1)) One Series gives 5 Xs (12 apart), ((2)) another 4 Ys (10 apart), both into a Point.

By chapter 9's rule they pair item by item, the shorter repeating its last: ((3)) 5 points, with a warning. The warning already says what to do: for every Y to meet all the Xs, **graft** Y.
::

## Grafting: one against all

::hero nodes-13/grid_view.png
With Y grafted: 4 rows of 5 points, 20 in all.
::

::fig {lang}/nodes-13/grafted.png
mark 456,125,14 1
mark 1010,59,25 2
mark 1154,520,14 3
::
::step
Right-click the Point's Y input and choose Graft. ((1)) A green G appears by the port.

Grafting puts each of the 4 Ys in a branch of its own. Each branch now holds one Y, which pairs with the whole list of 5 Xs: 5 points a branch, 4 branches, 20 points.

((2)) The panel lists the data by branch: `{0;0}` is the first branch, and the 5 in brackets its count. The wire out of the Point has become a **double line**, which means it carries a tree. ((3)) Tree Statistics gives the paths, each branch's length and the branch count, 4.
::

::tip Four modifiers on a port
An input's right-click menu has four modifiers: Graft (each item in a branch of its own), Flatten (everything in one branch `{0}`), Simplify (drop the path parts every branch shares) and Reverse (each branch's items in the opposite order). A modifier changes only what that input receives, with no extra node.
::

## One run per branch

::hero nodes-13/rows_view.png
4 branches of points, so Curve through Points draws 4 curves: one a row.
::

::fig {lang}/nodes-13/rows.png
mark 866,95,14 1
mark 949,191,22 2
::
::step
Curve through Points takes its points as a whole list (chapter 9). ((1)) Given a tree of 4 branches, it **runs once per branch**, ((2)) giving 4 curves, each through one row of 5 points.

This is what trees are most often for: letting a whole-list node work group by group. Without the tree, the 20 points would be threaded into one curve zigzagging back and forth.
::

## Flipping and flattening

::hero nodes-13/cols_view.png
After Flip Matrix the same 20 points are grouped by column: 5 curves running the other way.
::

::fig {lang}/nodes-13/flip.png
mark 753,44,25 1
mark 1058,44,25 2
mark 753,169,25 3
mark 1058,214,25 4
::
::step
((1)) Flip Matrix swaps rows and columns: 4 branches of 5 become 5 branches of 4, the i-th item of every branch going into the new branch i. ((2)) Curve through Points then draws 5 curves across.

((3)) Flatten Tree puts all the branches into one list: ((4)) List Length gives 20.
::

::step nodes-13/flat_view.png
Flattened and joined by a Polyline, the 20 points make one zigzag line, row after row. Flattening keeps the order; it only takes away the grouping.

The Flatten modifier on a port does the same. That is how chapter 4's Distance had the grid points flattened into its A input.
::

## Trees grow by themselves

::hero nodes-13/grow_view.png
4 curves each divided into 10, the points lifted by a rolling height, then flipped and threaded across into 11 curves: a net woven of curves.
::

::fig {lang}/nodes-13/grow.png
mark 419,27,25 1
mark 660,27,25 2
mark 1023,27,25 3
mark 1144,27,25 4
::
::step
Many trees need no graft: nodes make them. ((1)) Divide Curve gives a list of points each time it runs; given 4 curves, it runs 4 times and each run's points go into a branch of their own: 4 branches of 11.

((2)) The expression `sin(x/7)*cos(y/6)*6` works out a lift from each point's X and Y, and Move raises the points by it. The tree keeps its shape all the way.

((3)) Flipped into 11 branches of 4 and ((4)) threaded across by Curve through Points, the new curves weave a net with the original four.
::

## How trees pair up

::step
Once trees reach a node, pairing goes branch by branch:

- Both inputs a single branch: chapter 9's item by item, the shorter repeating its last.
- Several branches on one side, one on the other: **every branch** pairs with that whole branch. 5 branches against 25 numbers runs 5 × 25 = 125 times, and the node warns. For one to one, flatten the tree side; for every item against all, graft the other side.
- The same number of branches on both sides: first with first, second with second.

When a result makes no sense, rest the pointer on the output first: the tip gives the number of branches, each path and its count.
::

::ai Let an AI do it
An AI client writes grafts and flattens into the wires themselves: `"ys.Series -> pt.Y [graft]"`, `"grid.Points -> d.A [flatten]"`. `nodes op=data name=pt` reads back the whole output page by page, each item with its branch; the flow in `nodes op=explain` gives each node's count; and `nodes op=problems` puts warnings such as "a tree against a list, run many times" first.
::

::recap Recap
- A data tree has a branch per group, with paths like `{0;0}`; a tree's wire is a double line.
- Graft puts each item in a branch of its own, so it meets the other side whole.
- A whole-list node runs once per branch.
- Flip Matrix swaps rows and columns; Flatten merges branches into one list.
- Nodes such as Divide Curve on several curves grow trees by themselves.
::

**Try it**: in the grafting graph, take the graft off Y and graft X instead. Do the curves run across or along, and how many are there? Then replace Curve through Points with a Polyline and turn on its Closed.

Next chapter: Script nodes.
