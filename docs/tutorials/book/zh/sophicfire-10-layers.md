---
book: Sophicfire 教程
chapter: 10
title: 图层、属性、组和图块
kicker: 让模型有条理：什么放在哪一层，物体有哪些属性，哪些东西属于一起，哪些东西重复
---

::lead
小模型可以是一堆物体。大一点的模型需要条理，否则每次选东西都像在翻找。Sophicfire 给你四种办法：**图层**把物体分到一张张有名字的“纸”上，可以一起显示、锁定、上色；**属性**描述每个物体；**组**把几个物体绑在一起，点一下全部选中；**图块**把一个零件存一次，放很多次。
::

::learn 本章你会学到
- 图层：新建图层，把物体放上去，开关，锁定，颜色
- 属性面板：物体的图层、颜色和其他设置
- `Group` 和 `SelGroup`
- 图块：`Block` 和 `Insert`
::

::hero sf10/layers.png
一张凳子：凳面在 Base 层，凳腿在 Posts 层，每层有自己的颜色。
::

::fig {lang}/sf10/diagram_layers.svg
图层用来分类，组用来绑在一起，图块用来重复。红色标出各自作用的对象。
::

## 图层

凳子是五个盒子：

```
Box 0,0,0 60,40,0 4
Box 2,2,4 8,8,4 30
Box 52,2,4 58,8,4 30
Box 2,32,4 8,38,4 30
Box 52,32,4 58,38,4 30
```

建两个带颜色的图层，再把物体放上去：选中四条腿，运行 `ChangeLayer Posts`；选中凳面，运行 `ChangeLayer Base`。

```
-Layer New Posts #3b6fd4 Enter
-Layer New Base #d0603a Enter
ChangeLayer Posts
ChangeLayer Base
```

`ChangeLayer New 名字` 一步新建图层并把选中的东西移过去。`CopyToLayer` 把副本放到一个图层上，原件留在原处。

::step {lang}/sf10/layers_panel.png frame natural=0.42
图层面板（`Layer` 打开它）：((1)) 新建图层；每个图层那一行上：((2)) 当前图层的勾，新物体放在这一层；((3)) 灯泡，开或关；((4)) 锁，锁定或解锁；((5)) 颜色。点一下就改。双击图层名可以改名。
mark 68,92,30 1
mark 246,256,22 2
mark 296,256,22 3
mark 348,256,22 4
mark 392,256,22 5
::

::step sf10/sellayer.png
`SelLayer Posts` 选中 Posts 层上的所有东西：四条腿。
::

关掉的图层，上面的物体全部藏起来；锁定的图层，物体看得见但够不着。`OneLayerOn Posts` 一下子关掉其他所有图层，专心做一个部分时很方便。

## 属性

::step {lang}/sf10/properties.png frame natural=0.42
选中一条腿，打开属性面板：((1)) 面板；((2)) 它的图层，在这里就能改；((3)) 它的显示颜色，“ByLayer”表示用图层的颜色。
mark 134,36,32 1
mark 360,208,36 2
mark 340,280,36 3
::

每个物体都有自己的设置：名字、图层、显示颜色、线型、打印线宽、打印颜色。“ByLayer”的意思是“跟图层走”，所以改了图层的颜色，这一层上所有物体都跟着变。只有物体必须和图层不同时，才给它单独的颜色。在名字栏里给物体起的名字，以后可以用 `SelName` 找到。

## 组

::step sf10/group.png
选中四条腿编成组，再点其中一条：四条都选中了。

```
Group Posts
SelGroup Posts
```

`Ungroup` 把组拆开。组里的物体仍在各自的图层上。
::

## 图块

::step sf10/blocks.png
把整张凳子做成一个叫 `Stool` 的图块，再放三次：一次原样，一次转 30°，一次缩到 60 %。

```
SelAll
Block 0,0,0 Stool
Insert Stool 80,0,0
Insert Stool Rotation=30 160,0,0
Insert Stool Scale=0.6 240,0,0
```

`Block` 要一个基点和一个名字，用这个图块的第一个实例替换选中的东西。`Insert` 在一个点上再放一个实例。
::

图块在文件里只存一次，放多少次都一样，所以一百把椅子几乎不比一把重。改了图块的定义（`BlockEdit`），所有实例一起变。`Explode` 把一个实例炸回普通物体。

::fig {lang}/sf10/tab.png frame
((1)) 标准页：((2)) `Layer`，图层面板；((3)) `Properties`，属性面板。
mark 41,41,28 1
mark 974,76,24 2
mark 1016,76,24 3
::

::tip 按内容给图层起名
图层按它装的东西起名（墙、玻璃、柱子、尺寸），几个月后再看模型也一目了然，对你自己和收到文件的人都是。图层多了，用子图层（`Building::Floor1`）排好。
::

::ai 交给 AI
AI 客户端也这样整理：按编号选中后 `ChangeLayer New Walls`，用 `-Layer` 给图层上色或锁定，用 `name_object` 给物体起一个以后找得到的名字。`get_scene` 列出每个物体和它的图层，`find_objects` 按图层或名字找。
::

::recap 小结
- 图层给物体分类。`ChangeLayer` 把物体移到一个图层；图层面板开关、锁定图层，给图层上色。
- 属性面板显示并修改一个物体的设置；“ByLayer”跟着图层走。
- `Group` 把物体绑在一起；`SelGroup` 把它们一起选中。
- `Block` 把一个零件存一次；`Insert` 再放一次，可以转、可以缩。
::

**练一练**：把凳面放到绿色的 Seat 层，凳腿放到灰色的 Legs 层。全选，用 `Array 6 1 1 80 0` 复制成一排六张，再关掉 Legs 层：只剩下凳面。再打开它并锁定，试试还能不能选中一条腿。
