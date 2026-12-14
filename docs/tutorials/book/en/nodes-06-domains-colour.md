---
book: Sophicfire Nodes
chapter: 6
title: Domains and colour
kicker: From where to where, how many in between, and numbers turned into colour
---

::lead
Many parameters are not one number but a stretch: radii from 20 to 60, heights from 4 to 40, colours from cool to warm. This chapter shows how to hold such a stretch (a domain), how to take evenly spaced numbers from it, and how to turn a list of numbers into colours along a domain, so the model itself shows you where it is high and where it is low.
::

::learn In this chapter
- Domain: a stretch's start, end, length and middle
- Range: n evenly spaced numbers in a domain
- A set of concentric circles from those numbers
- A colour from hue, saturation and value
- Gradient: numbers into colours along a domain, painted onto geometry
::

::fig {lang}/nodes-06/diagram.svg
A domain is a stretch of the number line; Range takes evenly spaced numbers in it; Remap moves one stretch onto another; a gradient lays colour along a stretch.
::

## Domains and ranges

::step {lang}/nodes-06/domain.png
mark 600,59,44 1
mark 600,317,44 2
mark 1010,59,44 3
((1)) Domain makes a stretch from two numbers A and B, here two sliders at 20 and 60. It has four outputs: Start 20, End 60, Length 40 and Middle 40.

((2)) Range takes numbers **evenly** from a stretch: Start 20, End 60, Count 8 gives the eight numbers 20, 25.71, 31.43 … 60, both ends included. ((3)) The panel lists them.
::

::tip Series or Range
Chapter 2's Series takes a start and a **step**, and the count decides where it ends; Range takes a start and an **end**, and the count decides the step. If you know the spacing, use Series; if you know both ends, use Range.
::

## Concentric circles

::hero nodes-06/rings_view.png
Eight circles with radii from 20 to 60, evenly spaced.
::

::step {lang}/nodes-06/rings.png
The eight numbers from Range go straight into the Radius of a Circle on Plane, all centred on an XY plane at `60,60,0`: eight concentric circles.

Drag the count slider and the number of rings changes; drag the two end sliders and the innermost and outermost rings follow, with the rings between always evenly spread.
::

## Colour

::fig {lang}/nodes-06/colour.png
mark 456,125,14 1
mark 1010,59,25 2
mark 456,414,14 3
::
::step
Colour HSV makes a colour from four numbers: Hue (0 to 1 is once round the colour wheel), Saturation, Value and Alpha. ((1)) Here Hue is on a slider at 0.55, a cyan blue; ((2)) a Colour Swatch shows it.

Colours are data too, with a wire colour of their own: orange.

In the lower row, a Range of six numbers from 0 to 1 goes into ((3)) a Gradient's Parameter. Between its Lower Limit 0 and Upper Limit 1, the gradient turns each parameter into a colour; the panel lists the six. With nothing in its Colours input, the gradient uses a built-in preset.
::

## Colour by height

::hero nodes-06/towers_colour.png
Chapter 4's posts coloured by their height: the low ones cool, the tall ones warm.
::

::fig {lang}/nodes-06/towers.png
mark 712,136,14 1
mark 1120,27,25 2
::
::step
The attractor posts of chapter 4 once more: Remap moves the distances to 4 … 40, the extrusion heights. The bases are 7 × 7 Rectangles this time.

((1)) The same list of heights goes into a Gradient's Parameter, with Lower Limit 4 and Upper Limit 40, exactly the heights' range: the shortest post takes one end of the gradient and the tallest the other.

((2)) Custom Preview shows geometry in colours of your own: its Geometry is the extruded posts and its Colour the gradient. With the extrusion's own preview off, the viewport shows only the coloured posts.
::

::tip Match the limits
A gradient's limits have to match the actual range of its parameter. With limits 0 and 1 and heights from 4 to 40, every post falls past the far end of the gradient and all come out one colour. When unsure, take the smallest and largest from Bounds and wire them into the limits.
::

::ai Let an AI do it
Colouring by value is a handy check for an AI client: a height, an area or a distance to an attractor goes through a Gradient into a Custom Preview, then one `screenshot` shows whether the spread looks right. `nodes op=data name=grad` reads back every item's colour.
::

::recap Recap
- Domain: a stretch with its start, end, length and middle.
- Range: n evenly spaced numbers in a stretch, both ends included; Series is a start and a step.
- Colour HSV makes a colour from hue, saturation and value; colour wires are orange.
- Gradient turns numbers between its limits into colours; the limits must match the numbers' range.
- Custom Preview shows geometry in those colours.
::

**Try it**: in the concentric circles graph, also wire the Range into a Gradient (limits 20 and 60), and colour each circle with a Custom Preview.

Next chapter: Booleans and logic.
