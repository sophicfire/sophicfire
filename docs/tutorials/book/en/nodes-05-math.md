---
book: Sophicfire Nodes
chapter: 5
title: Maths, expressions and conditions
kicker: Operators, a one-line formula, conditions and rounding: numbers growing into form
---

::lead
The last chapter used Remap to turn distances into radii; that is one sum among many. This chapter lays out the everyday maths tools: single operator nodes, the Expression node that holds a whole formula on one line, Larger Than and Gate to choose by a condition, and Round to Multiple to snap numbers onto steps. The examples start from a row of numbers and end with a rolling field of curves, a levelled plateau and a set of terraces.
::

::learn In this chapter
- Operator nodes: a list of numbers times one number, plus another
- The Expression node: one formula instead of a chain of nodes
- A formula of two variables: a rolling field of points
- A condition: above a value, take another value
- Round to Multiple: smooth heights into steps
::

::fig {lang}/nodes-05/diagram.svg
Four heights for one row of points: a row of numbers, a sine wave, the wave cut off at a level, and the wave rounded into steps.
::

## Operator nodes

::fig {lang}/nodes-05/operators.png
mark 142,44,25 1
mark 340,93,14 2
mark 645,93,14 3
mark 1058,44,25 4
::
::step
((1)) A Series gives the six numbers 1 to 6. ((2)) Multiplication has a slider at 2.5 in B: all six are multiplied by the one number. ((3)) Addition's B has no wire; 100 is typed in its box.

((4)) The panel shows 102.5, 105, 107.5 and so on. A list against one number uses that number again and again, just as the one attractor was in chapter 4.
::

::tip The Math category
Addition, subtraction, multiplication, division, powers, remainders, minimum and maximum, rounding and the trigonometric functions each have a node, in the Math category of the node library. Pressing [[Tab]] on the canvas and typing the name is quickest: `mul` finds Multiplication.
::

## Expression: a formula on one line

::hero nodes-05/wave_line.png
Sixty points whose heights follow sin(x/a)·b, threaded into a wavy line.
::

::fig {lang}/nodes-05/expression.png
mark 458,71,18 1
mark 340,93,14 2
mark 340,161,14 3
mark 645,116,14 4
::
::step
A longer sum becomes a long chain of nodes that is hard to read. Expression holds the whole sum in ((1)) one box: `sin(x/a)*b`.

It has five variable inputs, x, y, z, a and b; wire the ones the formula uses. ((2)) x gets a Series of 60 numbers from 0 in steps of 2; ((3)) a and b get sliders: a sets the wavelength, b the height of the wave.

((4)) The result is the Z of a Point, the same Series its X, and Y is 60. The sixty points threaded into a curve give the wave above.
::

::step
An expression can hold `+ - * / % ^`, brackets, comparisons (true is 1), `and or not`, `if(condition, a, b)`, the functions `sin cos tan sqrt abs min max pow floor` `ceil round log exp` and others, and the constant `pi`. Angles are in **radians**: `sin(x)` is half way round its cycle when x is 3.14.

Write something it cannot read and the node turns red, with a message pointing at the place.
::

## Two variables: a rolling field

::hero nodes-05/field_view.png
21 × 21 points at height sin(x/a)·cos(y/a)·b, each column joined into a curve.
::

::fig {lang}/nodes-05/field.png
mark 356,35,25 1
mark 514,92,14 2
mark 758,92,14 3
mark 1087,35,25 4
::
::step
Square Grid lays out 21 × 21 points, 6 apart. ((1)) Deconstruct Point takes out each point's X and Y, ((2)) wired into the expression's x and y. The formula is now `sin(x/a)*cos(y/a)*b`: a wave each way, multiplied into a field of bumps and hollows.

((3)) X, Y and the new height make points again. ((4)) Curve through Points threads them. The grid's points come grouped by column, so there is one curve per column; chapter 13 explains this grouping.
::

::tip Tune the fewest things
This graph has only the two sliders a and b: a larger a gives fewer, wider bumps; a larger b gives higher ones. An expression gathers everything you might tune into a few variables, so it is plain what changes the model.
::

## A condition: levelling off

::hero nodes-05/clipped.png
Wherever the field rises above the level it is pressed flat onto it, like a plateau with its top sliced off.
::

::fig {lang}/nodes-05/condition.png
mark 600,27,25 1
mark 712,40,14 2
mark 712,53,14 3
mark 712,66,14 4
::
::step
((1)) Larger Than compares each height A with the level B (a slider at 4), giving a list of Yes and No.

Gate chooses by ((2)) its Switch: ((3)) on Yes it takes the level; ((4)) on No the height as it was.

The result is the points' Z: everything above 4 is pressed down to 4, and the low ground stays as it was.
::

::step
The same can be written in the expression: `min(sin(x/a)*cos(y/a)*b, 4)`, or `if(h > 4, 4, h)`. The nodes have the advantage that every step can be seen: put a panel after Larger Than and you know which points were cut.
::

## Rounding: steps

::hero nodes-05/terraces.png
Heights rounded to multiples of 3: the smooth rolling ground becomes terraces.
::

::fig {lang}/nodes-05/steps.png
mark 630,47,14 1
mark 630,62,14 2
mark 1106,29,25 3
::
::step
Round to Multiple takes ((1)) every height to the nearest ((2)) multiple of the slider step, here 3. Only the levels …, −3, 0, 3, 6, 9 are left.

((3)) This time a Polyline joins the points instead of a smooth curve, so the edges of the steps stay straight. Drag step lower and the terraces get closer together; at 0.5 the ground is nearly smooth again.
::

::ai Let an AI do it
Expression is the handiest node for an AI client: one `{"kind": "expression", "set":` `{"Expression": "sin(x/a)*cos(y/a)*b"}}` takes the place of a chain of operators, keeping the graph small and making `nodes op=explain` clearer. To change the form, it edits the formula or the two sliders, with no rewiring.
::

::recap Recap
- An operator node with a list against one number uses that number again and again.
- Expression: one formula, variables x, y, z, a and b, angles in radians.
- An expression of two variables fed by a grid's X and Y makes a rolling field.
- Larger Than and Gate choose by a condition; `min` or `if` say the same in a formula.
- Round to Multiple turns smooth values into steps.
::

**Try it**: in the field graph, change the formula to `sqrt((x-60)^2+(y-60)^2)` and see what shape you get; then wrap it in `sin(…/a)*b` for ripples spreading from the centre.

Next chapter: Domains and colour.
