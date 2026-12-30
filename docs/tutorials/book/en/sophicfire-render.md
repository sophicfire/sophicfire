---
book: Sophicfire Guide
chapter: 35
title: The render window: materials, scenes, walks, presentations and physics
kicker: The model in a live three.js scene: give it materials, switch day and night, walk in, play it as moving slides, then knock it down
---

::lead
The render window shows the model in a live scene: a sky, a sun and shadows, glass you can see through, bricks with joints. It follows the model: change the model and the window changes within a second. The same window lets you walk through the model in the first person, string a few views into a moving presentation, and let the model fall under gravity. What it draws is three.js (a common 3D library for web pages); a scene is a piece of code kept in the document, and AI is good at writing it.
::

::learn In this chapter you learn
- Opening the render window and its toolbar
- The ordinary scenes, Studio, Daylight, Waterfront and Night, and scenes written by AI
- Materials: automatic ones, the Materials panel in the right sidebar, your own images
- Walk: into the model in the first person
- Presentation: named views strung into moving slides; the Presentation Board to order them by their pictures, group them in sections and export a storyboard PDF
- Physics: the model as rigid bodies; take a column away, shake it, blow on it, keep the result
::

::hero render/hero.png
The building of this chapter: a 24 × 16 × 18 m box made into five storeys of flats by `BuildingFromMass`, its walls turned to brick, in the Night scene. The windows light up one by one, the same ones every time.
::

## Opening the render window

::fig {lang}/render/window.png frame
The render window in the Daylight scene: a toolbar on top, the picture below.
mark 110,17,18 1
mark 230,17,18 2
mark 318,17,18 3
mark 393,17,18 4
mark 490,17,18 5
mark 590,17,18 6
mark 662,17,18 7
mark 731,17,18 8
mark 808,17,18 9
mark 1155,17,18 10
::

::step
Three ways to open it: Render > Render Window..., the button after AI Render in the AI row under the viewports, or type `RenderWindow`. The window floats above the main window; drag it aside or onto another screen. Opening it again only brings it to the front; there is never a second one.

The toolbar, left to right:

- ((1)) Scene: Studio, Daylight, Waterfront and Night, the three environment scenes (Coast, Island and Inland, chapter 36), plus Document scene (when AI has written one);
- ((2)) Follow viewport: while ticked, the window's camera follows the active viewport; a drag in the window unticks it;
- ((3)) Reload: the page, the model and the scene loaded again;
- ((4)) Save Image...: one PNG at the width and height you give (twice the window by default);
- ((5)) Record Video...: the scene's animation drawn frame by frame into an H.264 .mp4 (1920 × 1080 at 30 frames per second by default);
- ((6)) Environment...: light the scene with your own environment image (.hdr, .exr, or a .jpg / .png panorama), with its intensity, its turn, and whether it shows as the background;
- ((7)) Walk, ((8)) Presentation, ((9)) Physics: the next three sections;
- ((10)) Status: the scene's name, the frame rate, triangles and objects; a scene error shows here, and a click lists all of the page's messages.
::

::step
Turning the view works as in the viewports: drag with the left or right button to turn, Shift or the middle button to pan, the wheel zooms towards the cursor. Pictures and videos are drawn frame by frame, not at the live frame rate, so a slow window does not spoil them.
::

::tip Mac, Windows and Linux
The render window uses the system's own web view: WebKit on the Mac, Microsoft Edge WebView2 on Windows (part of Windows 10 and 11; where it is missing, the window says to install it from Microsoft's website). The Linux version has no render window yet. For photo-like renderings there is also AI Render (chapter 33).
::

## Scenes

::grid4
render/scene_studio.png | Studio: a white seamless background, soft light, one key light with a shadow
render/scene_daylight.png | Daylight: sky and clouds, the sun where the viewport's Shadows setting puts it
render/scene_waterfront.png | Waterfront: water that moves and reflects, a quay underfoot
render/scene_night.png | Night: a night sky with stars and a moon, glass lit warm from inside
::

::step
The four pictures above are one twisted tower (made by a JavaScript script, see chapter 34) in the four ordinary scenes. To switch, choose another one under ((1)) Scene. The list also has three environment scenes, Coast, Island and Inland, with waves, weather, terrain and woods: chapter 36 is about them.

In **Night**, a building's glass lights up storey by storey and bay by bay: each glass object is split into storeys of about 3.4 m by its own height and bays of about 4.5 m along its surface; some are lit, some dark, each a little different, but the same every time you open it. Objects named or layered lamp, light, LED and the like glow, and the biggest few become real point lights. Bright things have a soft halo, in pictures and videos too.
::

::step
A scene is a piece of code kept in the document: save the 3dm and it is there next time; changing the scene is one undo step. Scenes other than the built-in ones are usually written by AI, as a three.js module:

```
import * as THREE from 'three';
export default function setup(sf) {
  // sf.scene, sf.camera, sf.renderer: three.js's own objects
  // sf.model: the model (metres, Y up); sf.sun: the document's sun direction
  // sf.onFrame((t, dt) => ...): called before each frame; sf.duration: the animation's length (s)
  // sf.material(which objects, material): change materials; sf.stage(object): mark it as staging
}
```

A scene written by AI shows as Document scene under ((1)). It stays in the list when you switch to Studio, Night or another built-in scene, so you can choose it again, and it is saved with the file; a built-in scene you changed becomes an entry of its own, such as Document scene 2 (Coast). To drop one, choose it, then Remove This Scene at the end of the list. When scene code fails, the model still shows (in default light), and the error and its line number appear in ((10)) Status.
::

::fig {lang}/render/scene_geometry.png frame
The scene code plants six street trees the model does not have: a slim bar appears under the toolbar.
mark 150,48,22 1
mark 1153,48,22 2
mark 1247,48,22 3
::

::step
Scene code is for the look: lights, materials, the camera, animation, and staging such as a ground, a sky or water (marked in the code with `sf.stage(object)`). When scene code adds forms the model lacks, a few trees or a car, the window says so: ((1)) a slim bar says how many and what they are;

- ((2)) Add to Model: they are added where they stand in the scene, as meshes on layer Render Scene (one undo step), and the scene hides its own copies, so there are never two;
- ((3)) Keep in Scene: they are the scene's props only; not asked again until the code changes.
::

## Materials

::pair
render/mat_auto.png | Nothing set: glass, frames, slabs, walls and roof each get a material automatically
render/mat_applied.png | In the Materials panel the walls got Brick, the roof Standing seam metal, the canopy Corten (weathering steel)
::

::step
Materials are automatic first. The render window looks at each object in turn:

- whether it is one of Sophicfire's building parts: window and curtain-wall glass become clear glass, frames dark metal, slabs, columns, beams and stairs concrete, walls plaster, railings steel, doors wood;
- whether its name or layer has a word it knows (English and Chinese, and common Italian, French, German and Spanish words): glass, concrete, steel, aluminium, copper, wood, stone, brick, water, lamp …;
- its own opacity and metallic: see-through becomes tinted glass, high metallic becomes metal;
- if none of these, its colour.

So good layer names get the materials nearly right.
::

::step {lang}/render/materials_panel.png frame natural=0.42
To change them, use the Materials panel in the right sidebar (Window > Panels > Materials):

- ((1)) Search: by English or Chinese name or by group;
- ((2)) 108 ready materials in 12 groups (Glass, Metal, Concrete, Stone, Wood, Masonry & tile, Plaster & paint, Roofing, Ground & landscape, Water, Plastics & membranes, Light). Select objects in the viewport and click a ball: they get that material, one undo step;
- ((3)) Apply to Layer: the material last clicked goes to every object on the layer in the list;
- ((4)) Remove Material: back to automatic, the old colour back too; Save as Asset... beside it keeps it in the Asset Library;
- ((5)) The selection's material: colour, roughness, metallic and opacity, set directly;
- ((6)) Texture...: one of your own images (.png, .jpg, .webp).
mark 285,121,30 1
mark 95,280,48 2
mark 440,677,40 3
mark 148,759,40 4
mark 300,1000,70 5
mark 205,1128,36 6
::

::step
**Textures** need no UV work: give the Tile size (how many metres wide and high one image covers on the surface) and a Rotation. Floors and roofs are tiled in plan, walls are unrolled along their surface, so bricks on a curved wall are not stretched. More Maps adds a normal map and a roughness map; an AO map goes in through scene code or AI. Images are kept as paths, not embedded in the 3dm; keep them in the 3dm's folder and they are found again after the whole folder moves.

A material is kept on the object (user text `material.Name` and its siblings), saved in the 3dm and carried by glTF / USD export. For one object, the scene code's `sf.material` wins, then the panel, then the automatic choice.
::

::tip Glass lets the light through
Glass casts no dark shadow. Sunlight through clear glass leaves only a faint shadow, through tinted glass a coloured patch on the ground, through frosted glass a paler one. Only the scene's main sun is treated this way.
::

## Walk

::hero render/walk.png
At the street corner, eyes 1.6 m up: hold W to walk forward, look round with the mouse.
::

::step
Click ((7)) Walk on the toolbar: you drop from where the window's camera is onto the ground below and see in the first person:

- [[W]] [[A]] [[S]] [[D]] or the arrow keys to walk, drag the mouse to look (or click once, then just move it);
- [[Space]] to jump, hold [[Shift]] to run;
- [[Esc]] to leave.

You are a capsule with a body: walls stop you, you do not pass through them; steps and kerbs up to 0.25 m are walked up and down, ramps are followed, anything higher stops you. Only shown objects collide, and nothing under 5 cm. When the model changes, what you collide with changes too.
::

## Presentation

::fig {lang}/render/show_window.png frame
Click ((8)) Presentation and the list of stops appears on the right, with the chosen stop's settings below it. The stop's title and caption are at the bottom left of the picture, its number at the bottom right.
mark 1118,200,50 1
mark 1029,278,24 2
mark 1029,316,24 3
mark 1000,443,24 4
mark 985,586,24 5
mark 985,702,24 6
mark 1118,377,24 7
::

::step
A presentation is a row of stops; each stop is a named view plus what the render window shows there. To make one:

- turn the window to a good view and click ((2)) Add View: the camera now is kept as a named view and becomes a new stop (while walking, it is the walker's eyes);
- in ((1)) the list, drag to reorder; double-click a stop to look at it in the window;
- give each stop ((4)) a title and a caption, how long it stays, ((5)) how it gets there (Glide, Straight cut, Fade), a scene (the last stop at Night, say), the sun's hour (Daylight, Waterfront and the three environment scenes follow it; Studio and Night have their own lights), a layer state, and ((6)) what happens while it stays (A slow turn, A slow walk in, The sun going round), or Walk here.

The presentation is kept in the document; each change is one undo step.
::

::step render/show_stop.png
Click ((3)) Play (or From Here) to play it full screen: [[→]], [[Space]] or a click for the next stop, [[←]] for the one before, [[Esc]] to end and get the window back. A glide swings round the target rather than through the building; the caption fades in once the camera has arrived. With Go on by itself ticked, each stop moves on when its time is up.

To export the presentation as one PNG per stop, or the whole of it as an MP4, ask an AI (see the end of this chapter); for a storyboard you can print or send, use the Presentation Board below.
::

### The Presentation Board: order the stops by their pictures

With more than a few stops, names in a list are hard to put in order. Click ((7)) Presentation Board... under the list (also Render > Presentation Board..., or type `PresentationBoard`) and each stop becomes a card with its picture. It is the same presentation as the list: change it in either place.

::step
- drag a card to another place or into another section; drag a section by ((1)) its handle to move all of it; the arrow beside it folds the section;
- write ((2)) the section's name, ((4)) the title, the caption and ((5)) the seconds on the card itself;
- double-click ((3)) the picture to see the stop in the render window;
- right-click a card: Play from Here, Start a Section Here, Duplicate, Remove;
- Add View adds what the render window shows now as a stop, Named Views... adds several at once;
- when the model has changed, old pictures are marked Out of date: click Update Pictures.

Each change is one undo step.
::

::fig {lang}/render/board.png frame
Each row is a section; the number of stops and the length of the whole are at the top left. A card holds the picture, the stop's number and title, its caption, how the camera gets there and how long it stays.
mark 30,91,16 1
mark 320,91,20 2
mark 183,214,40 3
mark 260,317,20 4
mark 262,470,26 5
::

### Export a storyboard PDF

::fig {lang}/render/board_pdf.png frame
Click Export PDF... at the top right of the board: choose the paper and how many stops go on a page on the left; the right shows the page as it will print, and you can turn the pages.
::

::step
The paper is A4, A3 or 16:9, with 3, 6 or 9 stops on a page. Write a project name, choose whether times, how the camera gets there and the date are shown, and let each section start a page if you like. The text in the PDF can be selected and searched. A caption too long for its place ends in "…" and you are told which stop it is: shorten it, or put fewer stops on a page.
::

## Physics

::step render/phys_before.png
A three-storey frame: 400 × 400 columns on a 6 m grid, one slab per bay, all plain boxes. Click ((9)) Physics and every shown solid becomes a rigid body under gravity: its mass from its volume and what it is made of (the words in its name or layer: concrete, steel, glass, wood, brick …); objects that touch are glued together, and the glue breaks only when it is strained too far. The ground stays fixed, and so do objects named or layered like it (ground, terrain, site, road …).
::

::pair
render/phys_during.png | The front row of ground-floor columns and two in the middle taken away: the slabs sag, the glue gives way joint by joint
render/phys_after.png | A few seconds later the whole frame lies in a heap
::

::step
The small arrow beside Physics holds the tools:

- Selected Objects Stay Fixed (tick it before starting), Start Again, Pause;
- Click Turns the View (the default), Click Takes an Object Away, Click Pushes, Click Swings a Wrecking Ball, Click Sets Off a Blast: choose one, then click in the picture;
- Earthquake (the ground shakes for eight seconds), Wind (a 30 m/s storm from the camera's left), Wind Stops;
- Keep the Result: a copy of each object that moved, where it is now, on a new layer Physics result, the originals hidden; one undo step.

The time steps are fixed, so the same actions give the same result every time, and a run can be recorded as a video.
::

::tip Big models, and what this is not
A big model of more than 800 objects is cut by place into about 200 chunks, each moving as one, and what stands on its lowest level (foundations, abutments, a ground floor's feet) is fixed; the status shows how far the preparation has got. Rigid bodies do not bend, they only come apart; slabs must be split by bay to fall. This is for pictures and for play, not structural analysis: never take its results as engineering.
::

::ai Letting AI do it
An AI client does everything in this chapter through MCP's `render_window` tool: open the window, write scene code (`op=set_scene`, answered with errors and line numbers), look at screenshots, give objects materials (`op=material`, the same user text the panel writes), walk (`op=play`), build and export presentations (`op=show`, `section=` to group stops, `action=export` for a PNG per stop, the whole show as an MP4 or a storyboard PDF), and run physics (`op=physics`). Writing files (pictures, videos, exports) needs the Full permission and asks you each time. `get_guide topic=render_window` is how AI learns to write scenes.
::

::recap Recap
- The render window: Render > Render Window..., the AI row's button, or `RenderWindow`; it follows the model and the viewport.
- Scenes: Studio, Daylight, Waterfront, Night, three environment scenes (chapter 36), or code written by AI; kept in the document, one undo step. When a scene adds forms the model lacks, they can be added to the model.
- Materials are automatic first; change them in the Materials panel: 108 ready materials, Apply to Layer, your own images.
- Walk: WASD, the mouse, Space, Shift; Esc leaves. Presentation: named views as moving slides, played full screen; the Presentation Board orders them by picture, groups them in sections and exports a storyboard PDF.
- Physics: rigid bodies, glue, take away, wrecking ball, earthquake, wind; Keep the Result puts it on a new layer.
::

**Try it**: Make a mass with `Box`, hand it to `BuildingFromMass` and open the render window. Give the walls a brick from the Materials panel and switch to Night to watch the windows light up; then add three stops, far away, the street corner and night, press Play, and export one page of storyboard from the Presentation Board.
