---
book: Sophicfire Guide
chapter: 34
title: Scripting and macros
kicker: Write a run of steps down once, replay it any time: macros, command files, JavaScript, Python and plugins
---

::lead
The third time you do the same few steps, it is time to write them down. Sophicfire has several ways to do that, from the simplest up: a macro is one command a line, kept in a panel; a command file is the same lines saved as a text file you can hand on; a JavaScript script is worked out inside Sophicfire and can loop and calculate; a Python script runs on its own on your computer and sends commands in one line at a time; a plugin wraps some Python into a new command with its own button. This chapter writes one example of each that really runs, then says how they relate to code generators, nodes and AI.
::

::learn In this chapter
- Typing a whole line on the command line: the command's name, its inputs and options
- Macros: writing, keeping and running them in the Macros panel
- Command files: `ReadCommandFile` reads a .txt, and stops at the line that fails
- JavaScript in the Script Editor: the `dn` interface, the whole script one undo step
- Python in the Script Editor: the `dnurbs` module, working the window through the control channel
- Plugins: install a folder, gain a command and a button
- Seven worked examples: a formula surface, attractors, recursion, points on a surface, a weave and a stair
::

::hero scripting/hero.png
The four examples of this chapter side by side: a spiral stair (a Python script), a straight stair (a command file), a field of posts of different heights (a JavaScript script) and a small pavilion (a macro). All are ordinary objects; each can be undone and changed further.
::

## From one command line to a program

::fig {lang}/scripting/diagram_ways.svg
Four ways of writing. Macros and command files are the same "one command a line", kept in different places; JavaScript is worked out inside Sophicfire, the whole script one step; Python runs outside Sophicfire and sends its lines in. Red is the moment what you wrote becomes the model.
::

::step
Every one of these is built from **command lines**: the command's name, then its inputs in the order it asks for them, plus options written as `Name=Value`. Such a line can be typed straight onto the command line:

```
Box 0,0,0 40,30,0 20
Circle Vertical=Yes 0,0,0 5
```

The first makes a 40 × 30 × 20 box in one go, without answering the prompts one by one. Points are written `x,y,z` with no spaces; where a single number is asked for, it is a length (a radius, a height). To see what a command wants, type `CommandHelp` and its name for its command card.
::

::step
Once you have lines, the only questions are where they are kept and who writes them:

- a few fixed commands you use often: keep them as a **macro**;
- the same lines to take to another computer or send to someone: a **command file**;
- loops and arithmetic (how tall is the 37th post): a **JavaScript script**;
- Python's libraries, or other programs on your computer: a **Python script**;
- a new command someone else can install and use: a **plugin**.
::

## Macros

::hero scripting/pavilion.png
A pavilion made by one macro kept in the Macros panel: a slab, four columns and a roof, six lines in all.
::

::step {lang}/scripting/macros_panel.png frame natural=0.6
Window > Macros... (the `Macros` command) opens the Macros panel on the right. At its top is the list of macros you have kept; click one and it shows below:

- ((1)) its name;
- ((2)) its lines: one command a line, as typed on the command line; a line starting with `#` is a comment, empty lines are skipped;
- ((3)) Run: plays it from the first line to the last, each line showing on the command line;
- ((4)) Save: keeps it under that name (the same name replaces it); Delete next to it removes it.

Double-clicking a macro in the list runs it too.
mark 330,50,26 1
mark 500,135,26 2
mark 70,778,26 3
mark 350,778,26 4
::

::step
The pavilion's macro is:

```
# Pavilion: a slab, four columns, a roof
Box 0,0,0 40,30,0 1.5
Cylinder 5,5,1.5 1.2 18
Cylinder 35,5,1.5 1.2 18
Cylinder 5,25,1.5 1.2 18
Cylinder 35,25,1.5 1.2 18
Box -3,-3,19.5 43,33,19.5 2
```

`Cylinder` takes the centre of its base, the radius and the height. Each line is one command and one undo step: undo once and the roof goes, once more and the last column goes.
::

::step
For longer macros there is Window > Panels > Macro Editor (the `MacroEditor` command): a larger editing area in a fixed-width font, with two buttons, Run and Save to Macros. Kept macros live in Sophicfire's settings; to take them to another computer, Tools > Export RUI File... (`ExportRuiFile`) writes them into one file together with your toolbar and panel settings, and Import Options reads that file back on the new computer.
::

::tip A macro's points are fixed
The coordinates in a macro are written in: every run makes the same thing in the same place. To make it work on what is selected, use commands that act on the selection (`SelLast`, `Move`, `Copy`), or leave a step where you click; to make a size follow a number, it is time for a script (the next two sections).
::

## Command files

::hero scripting/stair.png
A command file of eight lines: one step copied seven times, each copy 8 further and 3 higher, then a landing.
::

::step scripting/stair_first.png
A command file is just a text file with the same lines a macro has. Write this `stair.txt` in any text editor:

```
# stair.txt: one step, then seven copies, each 8 further and 3 higher
Box 0,0,0 24,8,0 3
SelLast
Copy 0,0,0 0,8,3 0,16,6 0,24,9 0,32,12 0,40,15 0,48,18 0,56,21
SelNone
# the landing at the top
Box -4,64,0 28,84,0 24
```

Its first line (after the comment) makes the lowest step, the picture shows just that. `SelLast` selects it; the first point of `Copy` is the base point, and each point after it places one copy.
::

::step scripting/stair.png
To read it: Tools > Commands > Read from File (the `ReadCommandFile` command) and pick the file, or type it on the command line with the whole path:

```
ReadCommandFile "/Users/me/Documents/stair.txt"
```

In each line, the first word is the command and the words after it are given as its inputs in order; the word `Enter` presses Return, `Esc` cancels, and a path with spaces in quotes counts as one word. If a line's words run out while its command is still waiting (for a point to be clicked, say), reading pauses until you click, then goes on with the next line.
::

::fig {lang}/scripting/cmdfile_error.png frame
A command file stops at the line that fails.
::

::step
When a line is wrong, reading stops at that line and says which line and why. Here line 4 has `Cpy` for `Copy`:

```
ReadCommandFile: stopped at line 4 of broken.txt (Cpy 0,0,0 0,8,3): there is no command "Cpy"
```

The lines already run stay in the model, each its own undo step. Fix the file, undo the half-made part, and read it again.
::

## JavaScript scripts

::hero scripting/posts.png
117 square posts in a 13 × 9 grid, taller the closer they stand to one point: twelve lines of JavaScript, one run, one undo step.
::

::fig {lang}/scripting/script_js.png frame
The Script Editor with JavaScript as the language, after a run.
mark 406,30,20 1
mark 910,31,20 2
mark 550,698,26 3
mark 794,31,20 4
::

::step
Tools > Script > Edit... (the `ScriptEditor` command) opens the Script Editor, a window of its own. ((1)) Choose JavaScript as the language, paste in the code and press ((2)) Run (or [[Cmd]] + [[Return]]). ((3)) The output pane below lists what was made, what the script printed and how long it took.
::

::step
The script is:

```
// posts that rise toward one point
const peak = [30, 20, 0];
let n = 0;
for (const i of dn.range(13)) {
  for (const j of dn.range(9)) {
    const p = [i * 5, j * 5, 0];
    const h = 4 + 22 * Math.exp(-dn.distance(p, peak) / 14);
    dn.box([p[0] - 1, p[1] - 1, 0], [p[0] + 1, p[1] + 1, h]);
    n++;
  }
}
print(n + " posts, the tallest at " + peak);
```

Every modelling function hangs on the global `dn`, and points are `[x, y, z]` arrays: `dn.box`, `dn.cylinder`, `dn.circle`, `dn.loft`, `dn.extrude`, `dn.union`, `dn.move`, `dn.rotate`, `dn.array` …; for reading the model there are `dn.objects`, `dn.bbox` and `dn.volume`; `dn.command("any command line")` runs an ordinary command. For the full list, have an AI ask `describe_script_api`, or open one of the ready-made scripts in the editor's Examples menu.
::

::fig {lang}/scripting/script_js_error.png frame
Line 8 fails: it is marked red and the whole script is taken back.
::

::step
JavaScript runs inside Sophicfire, and **the whole script is one undo step**; when a script fails, everything it had made is taken back and the model is as it was before. The failing line is marked red in the code (here `dn.box` was mistyped `dn.boks`), and that line in the output can be clicked to jump the cursor there.

A script cannot read or write files or reach the network, and stops after 120 seconds; it changes the model only through `dn`.
::

::step
Once a script has run, it is done: to change the posts' spacing you edit the code and run it again. If a script is something you will keep adjusting, add the two kinds of comment line `// @generator` and `// @param` at its top and press ((4)) Save as Generator: it becomes a code generator, its parameters become sliders, and changing a number re-makes it in place. Chapter 18 shows how.

Save and Save As... keep the script as a file; `ScriptEditor` followed by a file name opens a script file. Closing the editor only hides it: the script is still there when you open it again.
::

## three.js in scripts

::fig scripting/three_tower.png
24 floor plates and a core written with three.js geometry and landed in the model by `dn.addThree`: 25 solids, all exact NURBS. The same tower stands in chapter 35's four scene pictures.
::

::step
A JavaScript script also has a global `THREE`: three.js (r187), the most common 3D library on the web and the one AI writes best. Build forms with its geometries, groups and transforms, then hand them to `dn.addThree` to add them to the model:

```
// a twisted tower: 24 floor plates, each turned 4 degrees more than the one below
const tower = new THREE.Group();
for (let i = 0; i < 24; i++) {
  const plate = new THREE.Mesh(new THREE.BoxGeometry(30, 0.5, 18));
  plate.position.y = i * 3.6 + 0.25;
  plate.rotation.y = THREE.MathUtils.degToRad(4 * i);
  tower.add(plate);
}
const core = new THREE.Mesh(new THREE.CylinderGeometry(4, 4, 24 * 3.6, 48));
core.position.y = 12 * 3.6;
tower.add(core);
const r = dn.addThree(tower, { layer: "Tower", scale: 1000 });
print(r.ids.length + " objects: " + r.parts.map(p => p.kind).join(", "));
```

`dn.addThree(object, options)` takes a mesh, a group or a geometry:

- `as: 'auto'` (the default): exact NURBS where it can be exact (boxes, cylinders, spheres, cones, tori, extrusions, lathes …), a mesh elsewhere; `'nurbs'` insists on NURBS, `'mesh'` makes everything a mesh;
- `layer`, `name`, `color`: which layer, what name, what colour; `group: true` (or a group name) groups what lands;
- `scale`: how many model units one three.js unit is (1 by default; the tower is written in metres and the model is in millimetres, hence 1000);
- `yUp`: three.js has Y up, turned into the model's Z up by default; give `false` when the code is already Z up.

The answer's `ids` are the new objects, and `parts` says what each piece became (`kind`: solid, surface, mesh) and whether it is exact. The whole script is still one undo step.
::

::step
three.js add-ons come from `dn.three.addon(name)`, for instance rounded boxes from `dn.three.addon('RoundedBoxGeometry')` and text from `dn.three.addon('TextGeometry')`; the font text needs is made from one on your computer by `dn.three.font('Helvetica', {weight: 700})`. three.js loads only the first time a script uses it. The render window's scene code (chapter 35) is three.js too, so to bring something from a scene into the model, run the same code here.
::

## Python scripts

::hero scripting/spiral.png
A spiral stair from a Python script: a central column, twenty steps each turned 20° and raised 3, and an interpolated curve through the steps' outer ends as a handrail.
::

::fig {lang}/scripting/script_py.png frame
The same editor with Python as the language, after a run.
mark 431,32,20 1
mark 898,33,20 2
mark 972,33,20 3
mark 550,742,26 4
::

::step
The same editor with ((1)) Python as the language (the `EditPythonScript` command opens it set to Python). Paste in the code and press ((2)) Run. While the script runs, ((3)) Stop is live; ((4)) the output pane says which python3 was used, what the script printed and its exit code.
::

::step
The script is:

```
import math
import dnurbs

# the newel: a column in the middle
dnurbs.command("Cylinder 0,0,0 2.5 64")
for i in range(20):
    z = i * 3
    dnurbs.command("Box 2,-2.5,%g 16,2.5,%g 1" % (z, z))
    dnurbs.command("SelLast")
    dnurbs.command("Rotate 0,0,0 %g" % (i * 20))
    dnurbs.command("SelNone")

# a handrail through the outer ends of the steps
pts = []
for i in range(20):
    a = math.radians(i * 20)
    pts.append("%.2f,%.2f,%.2f" % (15 * math.cos(a), 15 * math.sin(a), i * 3 + 10))
dnurbs.command("InterpCrv " + " ".join(pts) + " Enter")
print(len(dnurbs.scene()), "objects")
```

Sophicfire hands the script the `dnurbs` module, which has only a few functions: `command(line)` runs one line as if typed on the command line and waits until it has run; `scene()` lists the objects; `state()` is the current state (which command is running, how many are selected); `history(n)` is the last n lines of the command history; `escape()` presses Esc.
::

::step
Python differs from JavaScript in a few ways:

- It uses the python3 on your computer (Sophicfire does not bring one): it looks in `/opt/homebrew/bin` and `/usr/local/bin` first, and says so in the output pane if there is none. So Python's own libraries are all there for you.
- The script runs outside Sophicfire and works the window through the **control channel**, the same way an AI client does. If Allow AI Control is off, you are asked whether to turn it on while the script runs; it is turned off again when the script ends.
- Every `command` that changes the model is one undo step (the stair above is forty-odd steps), and each line is marked [AI] in the command history.
- If you start a command yourself while a script runs, the script's next `command` fails rather than interrupting you.
::

::tip A Python script is a program
Through `dnurbs` a script can do no more than AI control allows; but Python itself is an ordinary program on your computer that can read and write files and reach the network. Run only scripts you wrote yourself or have read.
::

## Plugins

::hero scripting/points.png
The command a plugin adds, Random Points in Box: 80 random points scattered in a box (the thin lines are the box's twelve edges).
::

::step {lang}/scripting/plugins_tab.png frame
A plugin is a folder: a `plugin.json` that gives its name, version, permission tier and the commands it adds, with Python files and button icons beside it, and node kinds if it has any. Once it is installed there is a Plugins toolbar tab and a Plugins menu: ((1)) is the plugin's command, ((2)) opens the Plugin Manager.

The source folder `examples/plugins/random-points` holds an example plugin. With it installed, type:

```
RandomPointsInBox 0,0,0 30,30,30 80
```

Two corners and a count, and the 80 points are made in one step.
mark 42,86,26 1
mark 120,86,26 2
::

::step
Tools > Plugin Manager (the `PlugInManager` command) manages plugins:

- Install from Folder... and Install from Zip...: you are asked once first, shown its name, author, tier and the commands it adds;
- a tick on each row turns it on or off; Remove moves its folder to the Trash; Reload reads plugins you have changed; Open Plugins Folder;
- the tiers are the same three as for AI: Read Only, Modeling (the default) and Full; anything beyond its tier is refused, and a Full plugin is asked about each time it reads or writes a file.

One run of a plugin's command is one undo step, and Esc stops it at any time; if it is stopped or fails, what it made is taken back. As with Python scripts, a plugin's code runs with your rights: install only plugins you trust.
::

::step
Two more windows are for looking: Help > Plug-ins (`PlugIns`) lists the parts Sophicfire is made of, how many commands each has done, the libraries it uses and the python3 it found; Tools > Package Manager... (`PackageManager`) says that Sophicfire has no package server and downloads no code, and shows the folder your own scripts are kept in.
::

## Examples: a few classic algorithms

::hero scripting/ex_hero.png
Three of this section's examples together: a field of hexagonal prisms, lower the nearer they are to two attractor points; on one point a plant grown by recursion, on the other a seashell surface worked out from a formula.
::

::step
This section is seven complete examples, from simple to harder: a formula surface, graded hexagonal prisms, a recursive plant, circles sized by two curves, a diamond lattice shell, a weave and a landscape stair. They are rewritten from the author's earlier scripts: the algorithms are the old ones, the code is written anew for Sophicfire's `dn` interface.

Each example is a piece of JavaScript for the Script Editor (Tools > Script > Edit..., language JavaScript, paste it in, Run), the whole script one undo step. Sizes are in millimetres, and the first few lines hold the numbers to change. Where an example works on objects you select first, a short piece of code before it makes a sample set and selects them.
::

### A formula surface: a minimal surface and a seashell

::pair
scripting/ex_minimal.png | shape=minimal: a minimal surface that passes through itself
scripting/ex_shell.png | shape=shell nv=90: a seashell turning outwards
::

::step
Every point of a surface has two parameters, u and v. Give a formula that turns (u, v) into (x, y, z), take a few dozen values of u and of v across their ranges, and you have a grid of points; hand the grid to `dn.surface` as control points and it is a NURBS surface. Another formula, another surface.

Here two formulas sit in one table and `shape` picks one: `minimal` is a classic minimal surface (u and v from -2 to 2), `shell` is a seashell (v turns three times, the radius growing with v as it climbs). The `@param` lines at the top make it a generator (chapter 18).
::

::step
```
// @generator FormulaSurface
// @param shape text minimal  minimal or shell
// @param nu integer 40 min=8 max=120 step=1 points along u
// @param nv integer 60 min=8 max=160 step=1 points along v
// @param size number 80 min=10 max=400 step=1 rough size, mm
// @param lines integer 12 min=0 max=40 step=1 isocurves each way
const forms = {
  // a minimal surface, u and v from -2 to 2
  minimal: {u: [-2, 2], v: [-2, 2], k: 1 / 14,
    f: (u, v) => [u - u ** 3 / 3 + u * v * v,
                  v - v ** 3 / 3 + v * u * u,
                  u * u - v * v]},
  // a seashell: three turns, wider as it climbs
  shell: {u: [0, Math.PI], v: [0, 6 * Math.PI], k: 1 / 4,
    f: (u, v) => [v / 18 * Math.sin(u) * Math.cos(v),
                  v / 18 * Math.sin(u) * Math.sin(v),
                  v / 18 * Math.cos(u) + v / 6]},
};
const F = forms[params.shape];
if (!F) throw new Error("shape is minimal or shell");
const grid = [];
for (const u of dn.linspace(F.u[0], F.u[1], params.nu)) {
  const row = [];
  for (const v of dn.linspace(F.v[0], F.v[1], params.nv))
    row.push(dn.mul(F.f(u, v), params.size * F.k));
  grid.push(row);
}
const s = dn.surface(grid);
// a few isocurves, so the form reads in a line drawing
for (const t of dn.linspace(0, 1, params.lines + 2).slice(1, -1)) {
  dn.isocurve(s, "u", t, {normalized: true});
  dn.isocurve(s, "v", t, {normalized: true});
}
```

`dn.linspace(a, b, n)` gives n numbers evenly from a to b; `dn.mul(point, number)` scales the formula's points up to millimetres. The last lines draw a few isocurves each way (`dn.isocurve`), so the form reads in a line drawing.
::

::step
Click Save as Generator in the Script Editor: it runs once and makes the minimal surface. From then on, another shape or another count needs no change to the code; type on the command line:

```
RunGenerator Id=1 shape=shell nv=90
```
::

::step {lang}/scripting/ex_sliders.png frame natural=0.55
Or select the surface and open the Generator Sliders panel: drag `nu`, `nv`, `size` or `lines` and the surface is worked out again in place; `shape` is a text box, `minimal` or `shell`.
::

::step
**To vary it**: one more entry in `forms` is one more surface: give it the ranges of u and v, a scale `k` and the formula `f`, then pick it with `shape=` its name. Change the shell's `6 * Math.PI` to `4 * Math.PI` for one turn fewer; make `v / 6` bigger and the spire gets sharper. Few points make a looser surface, many keep closer to the formula.
::

### Graded prisms: smaller near the attractors

::fig scripting/ex_hex.png
24 × 18 hexagonal prisms in a honeycomb, smallest near the two attractor points, full size beyond 120 mm.
::

::step
The prisms stand in a honeycomb: column after column to the right, the columns 0.866 (√3 / 2) of the centre spacing apart, every odd column half a step up. For each centre, find the distance d to the nearest attractor; the smaller d, the smaller the hexagon and the lower its prism (twice the radius high). Past `reach` everything is full size.

The attractors are the Point objects in the model: place a few with the `Point` command before you run it, and the prisms shrink around them; with no point in the model, the script uses two of its own.
::

::step
```
// hexagonal prisms, smaller near the attractor points
const step = 12;            // mm from a centre to the next
const cols = 24, rows = 18;
const rMin = 1.5, rMax = 6.5; // corner radius, mm
const reach = 120;          // farther than this: full size
// the Point objects in the model, or two of our own
let att = dn.objects({kind: "Point"}).map(o => o.min);
if (att.length === 0) att = [[60, 50, 0], [190, 160, 0]];
for (const i of dn.range(cols)) {
  for (const j of dn.range(rows)) {
    // odd columns half a step up: a honeycomb
    const c = [i * step * 0.866, (j + (i % 2) / 2) * step, 0];
    let d = reach;
    for (const a of att) d = Math.min(d, dn.distance(c, a));
    const r = rMin + (rMax - rMin) * d / reach;
    const hex = dn.polygon(c, r, 6);
    dn.extrude(hex, 2 * r, {deleteInput: true});
  }
}
```

`dn.polygon(centre, radius, 6)` draws the hexagon (the radius to its corners), `dn.extrude` pulls it up into a prism, and `deleteInput: true` drops the hexagon afterwards.
::

::step
**To vary it**: turn the formula for `r` round (`rMax - (rMax - rMin) * d / reach`) and the prisms grow near the attractors instead; keep the size and change only the height, `40 * d / reach + 2` in place of `2 * r`, for a rolling field of posts. Change `step` and `rMax` together: with `rMax` no more than `step / 1.73` the hexagons never overlap.
::

### A recursive plant: a function that calls itself

::fig scripting/ex_plant.png
seed = 3, six generations: two or three bent twigs on every tip, shorter and bending wider the further out.
::

::step
**Recursion** is a function that calls itself. A plant grows just so: a twig's tip puts out a few new twigs, each of whose tips puts out a few more... In code that is one function, `grow(start, direction, generation, length, angle)`: it grows a few twigs from the start, then calls `grow` at each twig's tip, one generation on, the length times `lenK`, the angle times `angK`. The **stopping rule** is its first line: past `gens` generations it returns, or it would grow for ever.

Each twig is a curve of degree 2: the start, a middle point on the old direction, and an end picked at random in a cone round it; so a twig leaves along the line of the one before and then bends away. The next generation's direction is the twig's tangent at its end.
::

::step
```
// a plant that grows by calling itself
const seed = 3;               // the same seed, the same plant
const gens = 6;               // generations of twigs
const fewest = 2, most = 3;   // twigs on each tip
const len0 = 60, lenK = 0.75; // first twig (mm); x each generation
const ang0 = 40, angK = 1.1;  // widest bend (degrees); x each time
let s = seed;
function rnd() {              // a repeatable random number, 0 .. 1
  s = (s * 16807) % 2147483647;
  return s / 2147483647;
}
function turn(v, axis, deg) { // v turned round an axis
  const a = deg * Math.PI / 180, k = dn.unit(axis);
  return dn.add(dn.add(dn.mul(v, Math.cos(a)),
                       dn.mul(dn.cross(k, v), Math.sin(a))),
                dn.mul(k, dn.dot(k, v) * (1 - Math.cos(a))));
}
function grow(p, dir, g, len, ang) {
  if (g > gens) return;                 // where it stops
  const n = fewest + Math.floor(rnd() * (most - fewest + 1));
  for (const i of dn.range(n)) {
    // a tip in a cone round dir: bent by up to ang, any side
    let v = dn.mul(dir, len * (0.25 + 0.75 * rnd()));
    v = turn(v, dn.cross(dir, [0.3, 0.2, 1]), rnd() * ang);
    v = turn(v, dir, rnd() * 360);
    const tip = dn.add(p, v);
    // the twig leaves p along dir: its middle control point
    // is on dir, as far as the tip is along it
    const h = dn.length(v) / 2 /
              Math.max(0.2, dn.dot(dn.unit(v), dir));
    const mid = dn.add(p, dn.mul(dir, h));
    const twig = dn.curve([p, mid, tip], {degree: 2});
    dn.pipe(twig, 2.5 * Math.pow(0.75, g));
    // the same function again, one generation on
    grow(tip, dn.unit(dn.sub(tip, mid)), g + 1, len * lenK,
         Math.min(90, ang * angK));
  }
}
grow([0, 0, 0], [0, 0, 1], 1, len0, ang0);
```

`rnd()` is a random number of our own: the same `seed` gives the same run of numbers every time, so the same `seed` grows the same plant; another number, another plant. `turn` turns a vector round an axis by an angle.
::

::step
**To vary it**: one more in `gens` multiplies the twigs by about 2.5, and the running time too (six generations are about 270 twigs and twenty-odd seconds); `fewest = 0` lets some tips stop, and the plant thins out; `angK` below 1 straightens the outer twigs, above 1 spreads them; `lenK` near 1 makes the outer twigs as long as the trunk, like a shrub. `2.5 * Math.pow(0.75, g)` sets the pipes' thickness; for a line drawing, leave out the `dn.pipe` line and the curves are what remains.
::

### Graded circles: sized by the distance to two curves

::fig scripting/ex_circles.png
24 × 16 circles on a surface, smallest near the two curves and larger further off, their radius kept between 1.5 and 6 mm.
::

::step scripting/ex_circles_input.png
This example uses what is already in the model: a surface and two curves, selected before you run it. The picture shows the sample the code below makes: a gently waving surface and two curves on the ground.
::

::step
If you have no surface and curves to hand, run this first: it makes the three objects in the picture and selects them:

```
// a gently waving surface and two curves on the ground
const g = [];
for (const i of dn.range(6)) {
  const row = [];
  for (const j of dn.range(5))
    row.push([i * 60, j * 50, 12 * Math.sin(i) * Math.cos(j)]);
  g.push(row);
}
const s = dn.surface(g);
const c1 = dn.interpCurve([[0, 40, 0], [120, 90, 0], [300, 50, 0]]);
const c2 = dn.interpCurve([[0, 190, 0], [170, 130, 0],
                           [300, 200, 0]]);
dn.select([s.id, c1.id, c2.id]);
```
::

::step
Take points evenly over the surface's (u, v), every other row half a step over. At each: `dn.surfaceAt` gives the point on the surface and its normal; `dn.closestPoint` gives its nearest distance to each curve; the two distances added and times `k` are the radius, held between `rMin` and `rMax` with `Math.min` / `Math.max`. The circle is drawn at the point, square to the normal, so it lies on the surface.
::

::step
```
// circles on a surface, sized by the distance to two curves
const nu = 24, nv = 16;        // circles across and along
const rMin = 1.5, rMax = 6;    // the radius is kept in here
const k = 1 / 30;              // mm of radius per mm of distance
const sel = dn.selected();
const srf = sel.find(o => o.kind === "Brep");
const crv = sel.filter(o => o.kind.endsWith("Curve"));
if (!srf || crv.length !== 2)
  throw new Error("select one surface and two curves first");
for (const j of dn.range(nv)) {
  for (const i of dn.range(nu)) {
    // every other row half a step over
    const u = (i + 0.25 + (j % 2) / 2) / nu, v = (j + 0.5) / nv;
    const e = dn.surfaceAt(srf.id, u, v, {normalized: true});
    const p = Array.from(e.point), nrm = Array.from(e.normal);
    const d = dn.closestPoint(crv[0].id, p).distance +
              dn.closestPoint(crv[1].id, p).distance;
    const r = Math.min(rMax, Math.max(rMin, d * k));
    dn.circle(p, r, {normal: nrm});
  }
}
```

The point and the normal `dn.surfaceAt` gives must be turned into plain `[x, y, z]` lists with `Array.from` before they go to functions such as `dn.closestPoint` and `dn.circle`.
::

::step
**To vary it**: a bigger `k` makes the circles grow faster, and more of them stop at `rMax`; take the smaller distance in place of the sum (`Math.min(d1, d2)`) and only the parts far from both curves grow. For holes rather than circles: project the circles onto the surface (`Project`) and trim the surface with them.
::

### A diamond lattice shell: points on a surface joined into diamonds

::fig scripting/ex_diamond.png
A diamond lattice on a vault 400 × 240 mm: 14 × 8 cells, bars 2.5 mm in radius, one smooth SubD body (the surface hidden).
::

::step
First take a grid of (nu + 1) × (nv + 1) points on the surface. Then take every other 2 × 2 cell and join the middles of its four sides into a diamond: the middle of the left side, of the top, of the right, of the bottom. Neighbouring diamonds meet at their corners, and together they make a diagonal net.

The last step does not make a pipe on each line: it hands all the lines at once to `MultiPipe`, which wraps the whole net into **one** connected smooth SubD, with rounded joints grown at the nodes, no spheres to add and no seams to mend; and the result is still SubD, to push and pull further or thicken at one node. To pass it to other software or use it in Booleans, turn it into a NURBS polysurface with `ToNURBS` (`dn.toNurbs` in a script).

If you have no surface, run this first to make a vault and select it:

```
// a vault, 400 x 240 mm and 110 mm high
const g = [];
for (const i of dn.range(5)) {
  const row = [];
  for (const j of dn.range(5))
    row.push([i * 100, j * 60,
              [0, 90, 120, 90, 0][j] * (1 - 0.15 * Math.abs(i - 2))]);
  g.push(row);
}
dn.select([dn.surface(g).id]);
```
::

::step
```
// a diamond lattice shell on the selected surface
const nu = 14, nv = 8;     // divisions, both even
const r = 2.5;             // bar radius, mm
const srf = dn.selected().find(o => o.kind === "Brep");
if (!srf) throw new Error("select a surface first");
const P = [];              // a grid of points on the surface
for (const i of dn.range(nu + 1)) {
  P.push([]);
  for (const j of dn.range(nv + 1)) {
    const e = dn.surfaceAt(srf.id, i / nu, j / nv,
                           {normalized: true});
    P[i].push(Array.from(e.point));
  }
}
const bars = [];
for (let i = 0; i < nu; i += 2) {
  for (let j = 0; j < nv; j += 2) {
    // one diamond: the middles of the sides of a 2 x 2 cell
    const q = [P[i][j + 1], P[i + 1][j + 2],
               P[i + 2][j + 1], P[i + 1][j]];
    for (const n of dn.range(4))
      bars.push(dn.line(q[n], q[(n + 1) % 4]).id);
  }
}
// all the lines at once: one SubD body, the nodes grown smooth
dn.select(bars);
dn.command("MultiPipe Radius=" + r + " Cap=Round", "Enter");
dn.remove(bars);
```

`dn.command` runs an ordinary command: all the lines selected first, `MultiPipe`'s options after its name, and `"Enter"` to finish picking. Then `dn.remove` deletes the lines.
::

::step
**To vary it**: `nu` and `nv` must be even; `nu = 20, nv = 12` makes the diamonds smaller and the bars shorter. `MultiPipe` also takes `Sides=6` (six points a ring, a rounder bar) and `StrutSegments` (how many rings between two nodes). Each bar is a straight line between two points on the surface, so where the surface bends hard it leaves it a little; to keep the bars on the surface, take a few more surface points between the two and use `dn.interpCurve` in place of `dn.line`.
::

### A weave: over and under across a surface

::fig scripting/ex_weave.png
10 + 10 strands woven over and under on a waving surface (the surface hidden).
::

::step
The warp runs along v, the weft along u. At every crossing a strand is moved `depth` along the surface's normal, up or down: warp strand i at weft strand j is above when `(i + j)` is odd and below when it is even; the weft at the same point does the opposite. Add one point on the surface at each end, draw a smooth curve through the points, make it a pipe, and that is one strand.

If you have no surface, run this first:

```
// a waving sheet, 300 x 300 mm
const g = [];
for (const i of dn.range(6)) {
  const row = [];
  for (const j of dn.range(6))
    row.push([i * 60, j * 60,
              25 * Math.sin(i * 1.1) + 15 * Math.cos(j)]);
  g.push(row);
}
dn.select([dn.surface(g).id]);
```
::

::step
```
// strands woven over and under across the selected surface
const warp = 10, weft = 10;   // strands each way
const depth = 4;              // how far above / below, mm
const r = 3;                  // strand radius, mm
const srf = dn.selected().find(o => o.kind === "Brep");
if (!srf) throw new Error("select a surface first");
// a point on the surface moved along its normal: side 1 above,
// -1 below, 0 on it
function off(u, v, side) {
  const e = dn.surfaceAt(srf.id, u, v, {normalized: true});
  return dn.add(Array.from(e.point),
                dn.mul(Array.from(e.normal), side * depth));
}
for (const i of dn.range(warp)) {       // the warp, along v
  const u = (i + 0.5) / warp, pts = [off(u, 0, 0)];
  for (const j of dn.range(weft))
    pts.push(off(u, (j + 0.5) / weft, (i + j) % 2 ? 1 : -1));
  pts.push(off(u, 1, 0));
  dn.pipe(dn.interpCurve(pts), r);
}
for (const j of dn.range(weft)) {       // the weft, along u
  const v = (j + 0.5) / weft, pts = [off(0, v, 0)];
  for (const i of dn.range(warp))
    pts.push(off((i + 0.5) / warp, v, (i + j) % 2 ? -1 : 1));
  pts.push(off(1, v, 0));
  dn.pipe(dn.interpCurve(pts), r);
}
```
::

::step
**To vary it**: keep `depth` a little bigger than `r`, so two strands do not touch where they cross. Use `Math.floor((i + j) / 2) % 2` in place of `(i + j) % 2` for a twill, two over and two under; for the weft alone, delete the first loop.
::

### A landscape stair: steps between two sloping edges

::fig scripting/ex_stair.png
Six steps between two sloping edges, risers 150 mm; each step's nose is a bent line, bending a different way and by a different amount from step to step.
::

::step
Each sloping edge has a bottom end and a top end; their difference in height over the riser height is the number of steps, n. Divide both edges into n parts: the nose of step i runs from the i-th point on edge 1 to the i-th point on edge 2, bowed uphill in between (`wave * Math.sin(i * 0.9)`, changing from step to step). Step i's plan lies between noses i and i + 1, and is pulled up from the ground to its tread, `(i + 1) * riser`. The two edges differ in length and direction, so the steps are wider on one side than the other, like a fan.
::

::step
```
// a landscape stair between two sloping edges
const edge1 = [[0, 0, 0], [3000, 0, 900]];     // bottom, top
const edge2 = [[0, 2400, 0], [2200, 3200, 900]];
const riser = 150;        // mm
const wave = 250;         // how far a nose swings out, mm
const n = Math.round((edge1[1][2] - edge1[0][2]) / riser);
const flat = p => [p[0], p[1], 0];
// uphill: the two edges' directions, added, on the ground
const up = dn.unit(flat(dn.add(dn.sub(edge1[1], edge1[0]),
                               dn.sub(edge2[1], edge2[0]))));
// the nose of step i: from edge1 to edge2, bowed
function nose(i) {
  const a = flat(dn.lerp(edge1[0], edge1[1], i / n));
  const b = flat(dn.lerp(edge2[0], edge2[1], i / n));
  const bow = i === 0 ? 0 : wave * Math.sin(i * 0.9);
  return dn.linspace(0, 1, 7).map(t => dn.add(dn.lerp(a, b, t),
                       dn.mul(up, bow * Math.sin(Math.PI * t))));
}
for (const i of dn.range(n)) {
  const f = nose(i), b = nose(i + 1);
  const outline = dn.join([
    dn.interpCurve(f), dn.line(f[6], b[6]),
    dn.interpCurve(b.reverse()), dn.line(b[6], f[0])]);
  dn.extrude(outline, (i + 1) * riser, {deleteInput: true});
}
```

Each step's outline is four pieces: the front nose, a piece along edge 2, the back nose (walked backwards) and a piece along edge 1. `dn.join` makes them one closed curve, and `dn.extrude` pulls it up into a solid.
::

::step
**To vary it**: the edges' ends are the whole stair's shape: move the top of `edge2` outwards and the steps deepen on that side; a `riser` of 120 gives more, shallower steps. `wave = 0` gives straight noses; put another sequence in place of `Math.sin(i * 0.9)` and the noses swing with it. To use two lines already drawn in the model as the edges, read their `start` and `end` (from `dn.get(id)`) through `dn.selected()`.
::

## Which one to use

::step
The four ways of this chapter, plus a few from elsewhere in this book, chosen by what you want to do:

- **A few fixed commands**: a macro; to take them along or send them: a command file.
- **Many things worked out by a formula, once**: JavaScript in the Script Editor.
- **Worked out, then adjusted again and again**: a code generator (chapter 18), the same `dn` interface with its parameters as sliders.
- **A graph where you see how the data flows, recomputed whenever a slider moves**: nodes (chapter 32; a graph can hold JavaScript or Python script nodes too, see chapter 14 of the Sophicfire node book).
- **A node graph wrapped as a command for others**: a node tool (Tools > Save Node Graph as Tool..., chapter 32 and chapter 15 of the node book).
- **Python's libraries or other programs on your computer**: a Python script; as a command with a button: a plugin.
- **Letting an AI write it**: see the AI box below and chapter 33.
::

::ai Letting AI do it
An AI client takes the same roads. `run_command` and `batch` run command lines, as a macro does (`run_command` can also run `ReadCommandFile path`); `run_code` runs JavaScript with the same `dn` interface as the Script Editor, as one undo step, at the Modeling permission, and `describe_script_api` describes the interface; `run_script` runs Python, needs the Full permission, and asks you in Sophicfire every time. An AI should reach for commands and `run_code` first, and for Python only for what the model alone cannot do. Chapter 33 has the details.
::

::recap Recap
- The unit is the command line: the name, its inputs, `Name=Value` options; a whole line can be typed on the command line.
- Macros are kept in the Macros panel, command files as .txt read with `ReadCommandFile`; `#` starts a comment, and a failing line stops the run there.
- JavaScript runs in the Script Editor through `dn`, the whole script one undo step, taken back whole if it fails; save it as a generator to keep adjusting it.
- Python uses your computer's python3; `import dnurbs` sends commands through the control channel, each command one undo step.
- Plugins wrap Python into new commands; install, switch and remove them in the Plugin Manager, and only ones you trust.
- The seven examples share one way of working: take points on a grid or a surface, work out each one's size and direction from a distance, a formula or recursion, then hand them to `dn`'s modelling functions.
::

**Try it**: Make the pavilion macro two storeys: four more columns and another roof on top of the first (the new columns' bases at z = 21.5). Then rewrite it in JavaScript: a `for` loop making `floors` storeys, each with its columns (`dn.cylinder`) and roof (`dn.box`), and save it as a generator to see `floors` become a slider.
