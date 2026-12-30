---
book: Sophicfire Guide
chapter: 36
title: Environment scenes: coast, weather and site
kicker: Put the house by the sea, on an island or among trees, set the hour and the weather, then shape the ground, move the waterline and plant by hand
---

::lead
The scenes of the last chapter have a sky, a ground and light. An environment scene is a whole site, 2 km square: waves running up a beach, moving clouds, woods, grass and rolling ground. Put the building in it and see it in the morning, at dusk or in the rain; move the buildings, change the shore, raise the ground and plant trees right in the picture.
::

::learn In this chapter you learn
- The three environment scenes: Coast, Island and Inland
- The Environment panel: time of day, clouds, fog, rain, snow and wind
- Moving the buildings with the Site tools, or just one of them
- Changing the waterline and the ground, painting sand, earth and rock, planting, and erasing it all again
- What computer it needs, and what to do when it is slow
::

::hero environment/hero.jpg
The two small houses of this chapter: two boxes, each made into a two-storey building by `BuildingFromMass` and each put in a group of its own. The waterline has been pulled towards them, and a few palms planted beside them.
::

## Opening an environment scene

::pair
environment/coast.jpg | Coast: a long beach, the sea on one side
environment/island.jpg | Island: sea all round, woods in the middle
::

::pair
environment/inland.jpg | Inland: grass and woods, a ring of hills far off, no sea
environment/walk.jpg | Walk: in front of the houses, eyes at 1.6 m
::

::step
Open the render window (chapter 35) and choose Coast, Island or Inland under Scene at the top left. Building it the first time takes a few seconds.

The model stands on a level pad in the middle of the site, 2.5 m above the sea. Materials work as in the other scenes: those chosen in the Materials panel first, automatic ones otherwise. Walk, Presentation, Save Image and Record Video work as usual.

The terrain counts as ground: on a walk you go up and down with the slopes, and can wade into shallow water.
::

::tip What computer it needs
Environment scenes ask far more of the graphics card than the other scenes.

- Mac: macOS 26 or later, Apple silicon.
- Windows: Windows 10 or 11, a graphics card with Direct3D 12, its driver and Microsoft Edge WebView2 up to date.
- Linux: not yet (no render window).

Two cards have been tried: a GeForce RTX 2080 Ti runs at about 60 frames per second; a Quadro M2200 (a laptop card from 2017) at about 12, enough to look and save pictures, but turning the view and editing are sluggish. Integrated graphics have not been tried and will probably be slow too. When a scene cannot open, the middle of the window says why; Studio, Daylight and the other ordinary scenes ask for much less.
::

## Time and weather

::fig {lang}/environment/panel.jpg frame
The Environment button at the top right of the picture opens the panel.
::

::step {lang}/environment/panel_big.jpg frame natural=0.5
((1)) Environment opens and closes the panel. It is not the Environment... button of the toolbar, which chooses an image to light the ordinary scenes with.

- ((2)) Site chooses the site, Sea to the the side of the building the sea is on (north, east, south, west);
- ((3)) Sea and Plants: two ticks, with or without;
- ((4)) the Plants slider: how many;
- ((5)) Time: the time of day, 4:30 to 20:30; the sun, the sky and the shadows follow;
- ((6)) Clouds, Fog, Rain, Snow and Wind (the wind moves the waves and the plants);
- ((7)) Walk starts a walk;
- ((8)) Site tools opens the tools of the next three sections.

Time and weather change as you drag. Another site, or more or fewer plants, builds the scene again: wait a few seconds.
mark 40,34,15 1
mark 40,128,15 2
mark 40,222,15 3
mark 40,298,15 4
mark 40,350,15 5
mark 40,506,15 6
mark 157,724,15 7
mark 290,724,15 8
::

::grid4
environment/noon.jpg | 12:00
environment/evening.jpg | 17:54, the sun about to set
environment/night.jpg | 20:30, stars and moonlight
environment/rain.jpg | Rain
::

::pair
environment/snow.jpg | Snow. It falls through the air; it does not settle on the ground
environment/fog.jpg | Fog
::

::step
Every change in the panel is written into the scene's code and saved with the 3dm, so it is there the next time you open the file. [[Cmd]]+[[Z]] takes a change back.

At night the moon lights the ground and the buildings, but the windows do not light up. For lit windows use the Night scene of the last chapter.
::

## Moving the buildings

::fig {lang}/environment/house.jpg frame
The Building tool: the brick house is being dragged, with a yellow frame around it; the white one stays.
mark 796,480,60 1
::

::step {lang}/environment/site_big.jpg frame natural=0.5
Click Site tools in the panel: a tool bar appears at the top left, with Building chosen (the blue button). The left button now belongs to the tool, so turn the view with the right button, pan with the middle one (or [[Shift]] + the right one) and zoom with the wheel.

- Drag: move the building;
- [[Shift]] and drag left or right: turn it;
- [[Option]] and drag up or down: lift or lower it;
- ((2)) or type the numbers: metres east, metres south, height, turn. They place the whole model;
- ((3)) Pad: the ground around the building, Grass, Sand, Earth or As the site;
- ((4)) Undo takes the last change back, Done closes the tool bar.
mark 606,438,15 2
mark 606,552,15 3
mark 606,682,15 4
::

::step
**Moving one house only.** In Sophicfire's main window select all the objects of one house and type `Group`; give each other house a group of its own too. Back in the render window, the ((1)) yellow frame goes round the house under the mouse, and only that one moves when you drag. Dragging the ground, or an object in no group, moves the whole model.

This moves the objects themselves: the house has moved in the main window too, as one undo step. Locked objects stay where they are.
::

## The waterline

::fig {lang}/environment/shore.jpg frame
The Waterline tool: the blue line is the waterline, the white dots are where it was dragged. Here the middle dot is being pulled towards the houses; the water follows on letting go.
mark 686,461,18 1
::

::step
Choose Waterline: a blue line shows where the water meets the beach.

- Drag the line anywhere: a ((1)) point appears there, and the line runs smoothly through all the points;
- drag a point again to move it; [[Option]] and a click removes it;
- on letting go, the beach, the waves and the plants are worked out again, which takes a second or two.

There are two ways to bring a house closer to the sea: drag the waterline towards it, or drag the house towards the beach with Building. The Inland site has no sea, so this tool does nothing there.
::

## Ground and plants

::fig {lang}/environment/paint.jpg frame
A row of palms planted on the beach at the right, and a path of sand painted from the houses to the beach.
mark 499,632,52 1
::

::step {lang}/environment/paint_big.jpg frame natural=0.5
The other tools are brushes: hold the left button and paint on the ground. The ((1)) circle is the brush; when shaping the ground it is half as strong at the dashed circle and ends at the outer one. ((3)) Size sets how big it is.

- Raise, Lower, and Flatten, which levels the ground at the height where the stroke starts. Strength is metres a dab. Dig below the sea and the hole fills with water;
- Sand, Earth and Rock; no grass or trees grow where you paint them;
- Grass, Flowers, Trees, and Palms (with beach shrubs);
- Clear takes all plants away; the ground stays green. Paint Sand or Earth where you do not want green.
mark 606,370,15 2
mark 606,422,15 3
::

::step
**Erasing.** Tick ((2)) Erase, or hold [[Option]] while painting, to take that one kind away: with Trees chosen only trees go, with Rock only rock (the rock that shows by itself on steep slopes too). Raise, Lower and Flatten have no eraser; use Undo.

When grass hides the front of a house, paint over it with Clear, or set Pad to Sand. The ground does not level itself under a house you have moved; use Flatten where it needs it.
::

::tip When it is slow
- In the Environment panel pull the Plants slider down, or untick Plants; untick Sea when no sea is in view.
- Make the render window smaller.
- Plug the laptop in. On a Windows computer with two graphics cards, set Sophicfire to High performance under Settings > System > Display > Graphics.
- Pictures and videos are drawn frame by frame, so a slow window does not spoil them.
::

::tip What it cannot do yet
- Physics does not work in an environment scene; switch to an ordinary one for that.
- Textures show as their average colour; glass reflects the sky but does not refract.
- The plants are all tropical: palms, broad-leaved trees, shrubs, ferns and grass.
::

::ai Let AI do it
Just say it: "Put the houses by the sea, at dusk, a light wind, a row of palms to the east." AI writes the scene's code with the `render_window` tool (`op=set_scene`). The environment is one block, `export const environment = {...}`: `terrain` is the site, the waterline and the ground, `vegetation` the planting, `daylight` the time, `weather` the weather. It is the same block the panel and the Site tools write, so you can change something and let AI carry on from there.
::

::recap Recap
- Three environment scenes, Coast, Island and Inland, under Scene in the render window.
- The Environment panel: site, side of the sea, plants, time, clouds, fog, rain, snow, wind.
- Site tools: the left button is the tool's, the right one turns the view, the middle one pans, the wheel zooms.
- Put each house in a group of its own (`Group`) to move them one by one.
- Sand, earth, rock, grass, flowers, trees and palms can all be painted, and all erased.
- Everything is saved with the 3dm and can be undone.
::

**Try it**: make two boxes, turn each into a small building with `BuildingFromMass` and group each. Open Coast, move one of them closer to the beach, pull the waterline in a little, paint a path of sand between the two and plant a few palms beside it. Set the time to 17:30 and save a picture.

Environment scenes use the open-source Tidewater engine (MIT licence).
