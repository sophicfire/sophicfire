---
book: Sophicfire 教程
chapter: 11
title: 标注、注释和布局
kicker: 从模型到图纸：尺寸、说明、填充图案、实体的平面视图，以及要打印的图纸页
---

::lead
模型迟早要变成图纸：给车间、给客户、给审批部门。制图页里有需要的东西：量模型的尺寸标注，文字和引线，填充图案，把实体变成平面轮廓的 `Make2D`，以及把视图排在一张纸上的布局。这一章给一块平板标尺寸，再把一个实体画成四个视图。
::

::learn 本章你会学到
- 尺寸：`Dim`、`DimAligned`、`DimRadius`、`DimDiameter`、`DimAngle`
- 说明：`Text` 和 `Leader`
- `Hatch`：用图案填满闭合曲线
- `Make2D`：实体的平面图线
- 布局：`NewLayout`、详图和打印
::

::hero sf11/hatch.png
一块带两个孔的板，标了尺寸、写了说明、填了图案，全在顶视里画。
::

## 要画的板

::step sf11/plate.png
一块 100 × 60、有两个孔的板，在顶视里画成曲线：

```
Rectangle 0,0,0 100,60,0
Circle 30,30,0 12
Circle 75,30,0 8
```
::

## 尺寸

::step sf11/dims.png
`Dim` 先要量的两个点，再要第三个点定尺寸线的位置：

```
Dim 0,0,0 100,0,0 50,-15,0
Dim 100,0,0 100,60,0 115,30,0
Dim 0,30,0 30,30,0 15,70,0
```

第一条是长度，第二条是宽度，第三条标出大孔圆心离边 30。打开物件锁点（第 2 章），点会抓住角点和圆心。
::

`Dim` 沿 X 或 Y 量，看两点的方向更接近哪个。`DimAligned` 沿两点之间的斜线量，`DimAngle` 量两条线之间的角度。

在透视图里给墙标尺寸也一样：捕捉墙角的两点，再把尺寸线拉到墙的上方或旁边，尺寸就立在墙面上。离地的水平边，往上拉就立着，往旁边拉就水平着出去；地上的两点默认平躺。想换一种，按 Tab。已有尺寸的尺寸线也能捕捉，放第二排时捕捉第一排的端点，两排就对齐了。

放好的尺寸也能改：选中它，运行 `PointsOn`，拖量的点、尺寸线的一头或数字，数值会跟着变。

## 半径、说明和填充

::step sf11/notes.png
`DimRadius` 要一个圆或圆弧，再要一个放数字的点：点小孔，再在旁边点一下。`Leader` 画一条穿过几个点的箭头线，然后问它的文字：
::

```
DimRadius
Leader 30,42,0 45,55,0 60,55,0 Enter
Hole 24
```

`DimDiameter` 用法和 `DimRadius` 一样，给的是直径。`Text` 在一个点上放一行字：`Text 0,70,0 Plate 01`。

::step sf11/hatch.png
选中矩形和两个圆，运行 `Hatch`。外轮廓里面的曲线成了填充里的洞：
::

```
Hatch Pattern=Hatch1 Scale=20 Enter
```

`Pattern` 选图案（实心、斜线、网格等等），`Scale` 设间距，`Rotation` 设角度。

文字大小、箭头和小数位数来自标注样式。`EditAnnotationStyles`（或标注样式面板）一次改掉所有用这个样式的尺寸。

## 实体的平面视图

::fig {lang}/sf11/diagram_make2d.svg
`Make2D` 从一个或几个方向看实体，把看到的画成平面曲线，可以直接标尺寸。
::

::step sf11/make2d.png
第 6 章的支架（不带圆角），画成四个视图：
::

```
Polyline 0,0,0 60,0,0 60,0,8 8,0,8 8,0,40 0,0,40 Close
SelLast
ExtrudeCrv Solid=Yes DeleteInput=Yes 40
SelAll
Make2D View=FourViews HiddenLines=No Enter
```

`View=CurrentView` 只从当前视图画（先用 `SetView` 转好）；`FourViews` 画顶、前、右和一个透视，排在一起。`HiddenLines=Yes` 把看不见的边也画出来，用虚线，放在单独的图层上。这些曲线放在 Make2D 图层上，在模型旁边。

## 布局

布局是一张纸（A4、A3……），上面开着几个看模型的窗口，叫**详图**。`NewLayout` 问名字、纸张大小、先放几个详图，然后打开这张新图纸；视口下面的标签在模型和各张图纸之间切换。在详图里双击就进去操作（平移、缩放、定比例），在外面双击回到图纸。直接画在图纸上的文字和图框只属于这一张。`Print` 打印图纸，或存成 PDF。

::fig {lang}/sf11/tab.png frame
((1)) 制图页：((2)) `Dim` 线性尺寸标注；((3)) `DimRadius` 半径尺寸标注；((4)) `Text` 创建文字；((5)) `Leader` 引线；((6)) `Hatch` 填充图案；((7)) `Make2D`；((8)) 新建一个带四个详图的布局。
mark 1105,35,19 1
mark 158,59,17 2
mark 325,59,17 3
mark 381,59,17 4
mark 437,59,17 5
mark 521,59,17 6
mark 744,59,17 7
mark 18,59,17 8
::

::tip 最后再标尺寸
尺寸量的是它自己的两个点，和被量的物体没有关联。之后要是挪了一个孔，就把孔和它的尺寸一起选中一起挪，否则数字就不对了。单独移动或拉伸尺寸本身时，它会重新算数字。所以：先把模型定下来，再标尺寸。
::

::ai 交给 AI
AI 客户端用同样的行标尺寸（`Dim 0,0,0 100,0,0 50,-15,0`），点从 `get_scene` 和 `list_edges` 里读。`drawings` 一次调用排好整张图纸：视图、比例和图框。做 `Make2D` 之前它先用 `SetView` 转视图，因为图是从当前视图取的。
::

::recap 小结
- `Dim` 量两点之间；`DimAligned`、`DimRadius`、`DimDiameter`、`DimAngle` 管其余的。
- `Text` 和 `Leader` 写说明，`Hatch` 填满闭合曲线。
- `Make2D` 把实体从一个或四个视图画成平面轮廓。
- `NewLayout` 做一张带详图的图纸；`Print` 打印或存成 PDF。
::

**练一练**：画出本章的板，标出小孔到右边和到底边的距离。用 `DimDiameter` 代替半径标注，在下面加一行 `Text` 写上板的名字，再用 `Rotation=45` 给板填充图案。
