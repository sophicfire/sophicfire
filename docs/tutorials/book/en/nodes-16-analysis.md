---
book: Sophicfire Nodes
chapter: 16
title: The environment-analysis pack
kicker: Where the sun is, how long the shadows are, which faces get sun, what a window can see
---

::lead
The questions asked most often early in a design (does the ground floor get winter sun, where does the shadow fall, can this window see the park) can all be answered with a graph. The Environment pack is installed with Sophicfire, in the Environment category of the node library: sun position, sun path, EPW weather files, shadows, sunlight hours, solar radiation and sight lines. Its methods are published ones (the NOAA solar position equations, the EnergyPlus EPW file format); the code is Sophicfire's own. This chapter's site is Beijing (39.9° N, 116.4° E, UTC+8).
::

::learn In this chapter
- Sun Path: the sun's arcs across the sky through a year
- Sun Position: the sun's direction at a given date and hour
- Shadow: a block's shadow on the ground, and its area
- Sunlight Hours: hours of sun on each face of a mesh
- Sight Lines: which windows can see which targets
- Solar radiation and EPW weather files
::

::fig {lang}/nodes-16/diagram.svg
Environmental analysis in four steps: a year's sun path, the sun at one hour, the shadow it casts, the hours of sun on each face.
::

## Sun path

::hero nodes-16/path_view.png
A year's sun path in Beijing: one day in every 30, the arc the sun follows that day, radius 40.
::

::step {lang}/nodes-16/path.png
mark 60,125,10 1
mark 60,565,10 2
mark 440,125,10 3
Sun Path needs no other node. ((1)) Latitude, Longitude and Time Zone fix the place; ((2)) Day Step 30 takes one day in every 30; Radius 40 is the size of the sky dome drawn.

It gives each day's arc, ((3)) and for each hour the vector towards the sun, its altitude and azimuth, and the time as text. Vectors are given only while the sun is above the horizon.

The highest arcs are around midsummer, the lowest around midwinter. These vectors are what Sunlight Hours takes later.
::

::tip When north is not +Y
Every sun node has a North input: how many degrees north is turned anticlockwise from +Y. When the model is not drawn north-up, enter the angle and the sun comes from the right side.
::

## Sun position and shadow

::hero nodes-16/shadow_10.png
Midwinter, 10 in the morning: a block 12 × 8 × 12 casts its shadow to the north-west.
::

::step {lang}/nodes-16/shadow.png
mark 190,652,44 1
mark 456,216,25 2
mark 190,925,44 3
mark 1154,125,25 4
Sun Position gives the sun at one moment: ((1)) the hour is a slider, in local standard time, where 12.5 is half past twelve; ((2)) the month and day are 21 December.

((3)) Center Box makes the block: X, Y and Z run from the centre to each side, so 6, 4 and 6 make 12 × 8 × 12; moved up 6, it sits on the ground.

Shadow takes geometry and a sun vector and gives the outline of the shadow on the ground ((4)) with its area. With no plane given, it falls on the world XY plane.
::

::pair
nodes-16/shadow_15.png | The same day at 3 in the afternoon: the shadow has swung to the north-east.
nodes-16/shadow_june.png | Month 6: midsummer at 3 in the afternoon, a far shorter shadow.
::

::step
Drag the hour slider and the shadow swings round the block, long morning and evening, short at noon; once the sun is below the horizon there is no shadow. Set the month to 6 and the shadow at the same hour is much shorter: Beijing's sun stands nearly 47° higher at midsummer than at midwinter.
::

## Sunlight hours

::hero nodes-16/hours_view.png
Midwinter's hours of sun on each face of a block 12 × 12 × 18; the block to the south shades the lower part of its south face.
::

::step {lang}/nodes-16/hours.png
mark 34,161,25 1
mark 142,486,44 2
mark 753,46,44 3
mark 951,139,25 4
Sunlight Hours needs four things:

- ((1)) sun vectors: a Sun Path for 21 December only, one vector an hour;
- ((2)) the mesh to measure: a Mesh Box 12 × 12 × 18, divided 6 × 6 × 9, one value per face;
- ((3)) what blocks the light: a low block 36 × 8 × 8 standing on the ground 22 to the south;
- ((4)) how long each vector stands for: 1 hour.

It gives each face's hours of direct sun, and the mesh coloured by them. The upper south face gets the most sun; the lower part loses some to the block in front.
::

::tip Coarse first, fine later
Sunlight Hours and Solar Radiation cast rays from every face towards every sun vector: faces times vectors, which is slow. Try a coarse mesh and a large Day Step first, and refine once the result looks right. Timing in the toolbar (chapter 15) shows how much of the time they take.
::

## Sight lines

::hero nodes-16/sight_view.png
Six window points, three targets and a wall: the lines that see and the lines that are blocked drawn apart.
::

::fig {lang}/nodes-16/sight.png
mark 356,35,25 1
mark 113,171,25 2
mark 600,35,25 3
mark 1087,35,25 4
::
::step
Sight Lines needs ((1)) viewpoints (a row of six windows, 6 high), ((2)) targets (three points in a panel) and ((3)) obstacles (a wall 20 × 2 × 20).

It gives the lines that see, the lines that are blocked, for each viewpoint and target whether it is seen, and how many targets each point sees, as a count and a percentage. ((4)) The panel lists the percentage for each of the six windows: those behind the wall see less.
::

## Solar radiation and EPW

::step
Solar Radiation works out the solar energy each face receives over a period (kWh/m²). It needs hourly direct normal and diffuse horizontal radiation, which come from an **EPW** weather file: the Read EPW node reads one and gives the location and the weather for all 8760 hours of the year.

EPW is the open format EnergyPlus uses, and there are files for weather stations all over the world. With the EPW for the project's city wired in, the rest is wired just like Sunlight Hours: a mesh, its surroundings and a period.
::

::ai Let an AI do it
An AI client finds these nodes with `nodes_kinds query="sun"`; their kinds are written like `native:Environment/sun.path`. Make the hour a named slider (here `hour`) and `nodes op=params values={"hour": 9}` changes it again and again for screenshots to compare; `nodes op=profile` shows how long sunlight and radiation took.
::

::recap Recap
- Sun Path: latitude, longitude, time zone and a day step draw a year of sun arcs and give the sun vectors.
- Sun Position: the sun's direction at a date and hour, in local standard time.
- Shadow: geometry and a sun vector give the outline on the ground and its area.
- Sunlight Hours: a mesh, its context and sun vectors give hours per face.
- Sight Lines: viewpoints, targets and obstacles give the share seen.
- Solar Radiation uses hourly data from an EPW weather file.
::

**Try it**: set the Sun Path's latitude to 0 (the equator) and then 60, and see how the arcs rise and fall; then, in the sunlight hours graph, move the blocking block nearer, to Y = −14, and see how much sun the south face loses.

Next chapter: Letting AI build graphs.
