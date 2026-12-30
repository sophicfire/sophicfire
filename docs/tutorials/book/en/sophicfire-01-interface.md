---
book: Sophicfire Guide
chapter: 1
title: The interface
kicker: Where things are, and how a command asks you for what it needs
---

::lead
Sophicfire is a NURBS modeller: it draws exact curves, surfaces and solids, and it can also work with SubD and meshes. Everything you make comes from a command. You start one from a button, a menu or the command line, then you answer its questions one at a time: a point, a number, an option. This chapter shows the window, then follows one command, `Box`, from start to finish.
::

::learn In this chapter
- The parts of the window and what each one is for
- How the command line asks, and how to answer it
- Changing the last command's numbers in the Adjust panel
- Toolbar tabs, the sidebar, the panels and the status bar
- Moving around the views with the mouse
::

::hero sf01/box.png
This chapter's result: a box 40 × 30 × 20, made with one command and three answers.
::

## The window

::hero {lang}/sf01/window.png frame
The main window with a box selected: ((1)) toolbar tabs; ((2)) the buttons of the current tab; ((3)) the sidebar; ((4)) the four viewports; ((5)) the command line and its history; ((6)) the panels (here Layers); ((7)) the column that switches panels; ((8)) the status bar; ((9)) the AI row.
mark 585,10,20 1
mark 229,31,20 2
mark 29,229,26 3
mark 310,178,46 4
mark 31,630,23 5
mark 1185,153,46 6
mark 1283,229,17 7
mark 459,724,18 8
mark 115,584,18 9
::

The middle of the window is the four **viewports**: Top, Perspective, Front and Right. They show the same model from different sides. The Perspective view is the one you turn around; the other three look straight along an axis and are handy for drawing exactly.

Above the viewports are the **toolbar tabs**. Each tab is a group of buttons for one kind of work: Standard, Curve Tools, Surface Tools, Solid Tools, Transform and so on. Click a tab's name and its buttons show in the row below. On the left, the **sidebar** holds the commands you reach for most: points, lines, curves, surfaces, solids and the basic transforms. It has two pages, Main and SubD.

Below the viewports is the **command line**. Every command, wherever you start it, talks to you here. On the right are the **panels**: Layers, Properties and more, switched with the icons in the narrow column at the far right. At the very bottom is the **status bar**, with the cursor's coordinates, the current layer and switches such as Grid Snap, Ortho and Osnap.

## The command line

::fig {lang}/sf01/diagram_box.svg
A command is a short conversation: its name, then one answer per question. Red is what each answer adds.
::

::step {lang}/sf01/cmd_prompt.png frame
Type `Box` and press [[Enter]]. The command line now asks for the first corner of the base. The blue words in brackets are **options**: click one, or type its name, to change how the box is drawn (from its centre, from three points, standing up).
::

::step sf01/box.png
Answer each question and press [[Enter]] after it:

```
Box
0,0,0
40,30,0
20
```

`0,0,0` is the first corner, `40,30,0` the opposite corner, `20` the height. You can also click the points in a viewport instead of typing them.
::

A point is written `x,y,z` with no spaces. If you leave out `z`, the point lies on the construction plane (chapter 2). A single number where a point is asked means a distance: a height, a radius, a length.

In this book a command and its answers are often written on one line, like this:

```
Box 0,0,0 40,30,0 20
```

Read it as "start `Box`, then give these answers in this order". When you type by hand, give them one at a time as above. The word `Enter` in such a line stands for pressing [[Enter]] (to accept or finish). A whole line like this runs as it is in a command file (`ReadCommandFile` plays a text file with one command per line) and from an AI client (see the AI box at the end of the chapter).

Three keys do most of the steering:

- [[Enter]] finishes the current step, accepts a default, or ends a command that collects several things. On an empty command line, [[Enter]] or [[Space]] runs the last command again.
- [[Esc]] cancels the command that is running.
- `Undo` ([[Cmd]]+[[Z]]) takes back the last command; `Redo` puts it back.

::tip Keys on the Mac, on Windows and on Linux
This book gives the Mac's keys first and the Windows keys in brackets: Cmd (⌘) on the Mac is Ctrl on Windows, and Option (⌥) is Alt; on Linux the keys are the same as on Windows. Keys without brackets are the same everywhere, such as [[Shift]], [[Space]], [[Esc]] and [[Tab]]. [[Enter]] is marked return on some Mac keyboards. The pictures were taken on a Mac; the windows and menus on Windows and Linux are much the same.
::

## Changing what you just made

::step {lang}/sf01/adjust.png frame natural=0.42
When a command finishes, the **Adjust** panel at the lower right shows its last numbers. Type a new height, 25 for example, and press [[Enter]]: the box is remade at the new height. There is no need to undo and start again.
::

## Tabs, buttons and the sidebar

::fig {lang}/sf01/tab.png frame
((1)) The Standard tab. Some of its buttons: ((2)) `New`, a new empty model; ((3)) `Undo`; ((4)) `Zoom Extents`, fit everything into the view; ((5)) `4View`, back to four viewports; ((6)) `Layer`, the Layers panel.
mark 49,41,28 1
mark 27,76,24 2
mark 357,76,24 3
mark 562,76,24 4
mark 686,76,24 5
mark 974,76,24 6
::

Hover over a button and its name shows. Many buttons hold two commands: a left click runs one, a right click the other (`Open` and `Import`, `Undo` and `Redo`). A small triangle in a button's corner means it opens a flyout: hold the mouse on it, and a row of related buttons appears.

::step {lang}/sf01/sidebar.png frame natural=0.2
The sidebar on the left: ((1)) `Box`; ((2)) `Circle`; ((3)) `Move`. Most of the buttons here have flyouts with the other ways of drawing the same thing.
mark 42,462,38 1
mark 42,214,38 2
mark 108,834,38 3
::

## Panels

::step {lang}/sf01/panel_properties.png frame natural=0.42
Select the box and open the Properties panel: ((1)) the panel's name; ((2)) the box's layer, which you can change here; ((3)) Modifiers, changes that stay live on the object (later chapters use them).
mark 134,36,32 1
mark 434,210,36 2
mark 112,750,32 3
::

The panels sit on the right. The narrow column of icons at the far right switches between them: Layers, Properties, and others that later chapters use. The Properties panel always shows what is selected: its type, name, layer, colour and, for a solid, whether it is closed.

## The status bar

::fig {lang}/sf01/statusbar.png frame
From left to right: the Object, Point, Edge and Face buttons (what a click picks, on SubDs and solids alike; keys [[0]], [[1]], [[2]], [[3]]), the cursor's coordinates, the units, the current layer, then the first switches: Grid Snap, Ortho, Planar, Osnap.
::

::fig {lang}/sf01/statusbar2.png frame
Further right: SmartTrack, Gumball, Auto CPlane, Record History, Filter, Rotate, Sym, Soft, Sketch, Drag. Click a switch to turn it on or off. In a narrow window the less used ones move into the » menu at the right. Chapter 2 explains Grid Snap, Ortho and Osnap.
::

::tip The mouse in the viewports
- Right-drag in the Perspective view turns the view around the model; in Top, Front and Right it pans.
- [[Shift]] + right-drag, or a middle-drag, pans in any view.
- [[Shift]] + right-click, without dragging, opens a menu: the one-shot snaps while a command runs, otherwise the menu of the object under the cursor.
- The wheel zooms in and out at the cursor.
- Double-click a viewport's name (Top, Perspective …) to fill the window with it; double-click again to get the four back.
- Click an object to select it; click empty space to clear the selection.
::

::ai Let an AI do it
An AI client connected to Sophicfire runs the same command lines with `run_command`, for example `Box 0,0,0 40,30,0 20`, whole lines at once. Each line it runs shows in the command history marked `[AI]`, so you can see what it did, and `Undo` takes it back like anything you did yourself. What an AI may do is set in Tools > MCP Permissions.
::

::recap Recap
- The window: tabs and buttons on top, the sidebar on the left, four viewports in the middle, the command line below, panels on the right, the status bar at the bottom.
- A command asks one question at a time. Answer with a point (`x,y,z`), a number or an option, then [[Enter]].
- [[Enter]] finishes or repeats, [[Esc]] cancels, `Undo` takes back.
- The Adjust panel changes the last command's numbers without starting again.
::

**Try it**: make a box 60 × 40 × 10 from `0,0,0`, then use the Adjust panel to make it 30 high. Right-drag in the Perspective view to look at it from below, then double-click the word Perspective to make that view fill the window.
