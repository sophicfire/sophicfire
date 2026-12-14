---
book: Sophicfire 教程
chapter: 4
title: 曲线
kicker: 直线、圆弧和自由曲线：画出来，改好它，再从别的物体上取曲线
---

::lead
曲线是第一步。几乎每张曲面都是从曲线来的：推一条轮廓，转一个截面，放样几个截面。曲线好，曲面才好。这一章先画几种基本曲线，讲清楚控制点曲线和穿过点的曲线有什么不同，再把曲线改成一个干净的轮廓，最后从实体上取下曲线。
::

::learn 本章你会学到
- 画线：`Line`、`Polyline`、`Rectangle`、`Circle`、`Arc`、`Ellipse`、`Polygon`、`Curve`、`InterpCrv`、`Helix`
- 控制点：`Curve` 和 `InterpCrv` 各自怎样对待你给的点
- 曲线工具页：`CurveBoolean`、`FilletCorners`、`Offset`、`Rebuild`
- 从物体取曲线：`Contour` 和 `Intersect`
::

::hero sf04/draw_all.png
每样一个：直线、多段线、矩形、圆、圆弧、椭圆、六边形；后排是穿过点的曲线、控制点曲线和一条螺旋线。
::

## 画曲线

画线的命令都在侧栏里，每条都按顺序问点。上面前排这些线是这样画的：

```
Line 0,0,0 30,0,0
Polyline 40,0,0 50,20,0 60,0,0 70,20,0 Enter
Rectangle 80,0,0 110,20,0
Circle 130,10,0 10
Arc 160,0,0 170,0,0 180
Ellipse 195,10,0 210,10,0 195,17,0
Polygon NumSides=6 235,10,0 245,10,0
Helix Turns=4 175,50,0 175,50,30 10
```

- `Line` 要两个端点。`Polyline` 要任意多个点；[[Return]] 结束，`Close` 闭合。
- `Rectangle` 要两个对角，`Circle` 要圆心和半径。
- `Arc` 要圆心、起点和一个角度（这里是半圈）。
- `Ellipse` 要中心、一根轴的端点，再要另一根轴的端点。
- `Polygon` 要中心和一个角点；`NumSides` 设边数。
- `Helix` 要轴的底和顶，再要半径；`Turns` 设绕几圈。

## 控制点，还是曲线上的点

::fig {lang}/sf04/diagram_curve.svg
同样五个点，两种用法。`Curve` 把它们当控制点，拉着曲线走；`InterpCrv` 从每一个点上穿过。
::

::step sf04/interp_vs_curve.png
下面是穿过五个点的 `InterpCrv`；上面是 `Curve`，用同样的五个点，往上挪了 40：
::

```
InterpCrv 0,0,0 15,20,0 30,0,0 45,20,0 60,0,0 Enter
Curve 0,40,0 15,60,0 30,40,0 45,60,0 60,40,0 Enter
```

曲线必须经过确定的位置时（比如从图纸上量来的轮廓）用 `InterpCrv`。凭眼睛塑形时用 `Curve`：它的控制点给出更顺、更匀的曲线，挪一个点，只柔和地改变附近一段。

## 改出一个轮廓

一块板的轮廓，分四步：两条简单的线，合成一个轮廓，倒圆角，偏移。

::step sf04/edit_1.png
一个矩形，一个和它的角重叠的圆：

```
Rectangle 0,0,0 80,50,0
Circle 80,50,0 20
```
::

::step sf04/edit_2.png
两个都选上，运行 `CurveBoolean`。两条线把平面分成三块：只在矩形里的、只在圆里的、两者重叠的。在每块要留下的区域里点一下（这里三块都要），再按 [[Return]]：围着它们的外轮廓变成一条闭合曲线。只点重叠的那块，得到的就是两者共有的形。
::

```
CurveBoolean DeleteInput=Yes 40,25,0 75,45,0 90,60,0 Enter
```

::step sf04/edit_3.png
选中轮廓，一次把所有角都倒圆：

```
FilletCorners 6
```

`Fillet` 做同样的事，但只对你点的两条曲线之间的那一个角。
::

::step sf04/edit_4.png
`Offset` 在一定距离处做一条平行的副本。那个点说明往哪边偏：这里是往里。

```
Offset 5 40,25,0
```
::

其他天天用的修改：`Join` 把首尾相接的曲线组合成一条；`Explode` 把一条拆开；`Trim` 剪掉曲线超出其他曲线的部分；`Split` 在交点处把曲线断开，但什么也不删。

## 点少一些

::pair
sf04/rebuild_1.png | 一条穿过九个点、弯来弯去的 `InterpCrv`，用 `PointsOn` 显示出它的控制点
sf04/rebuild_2.png | `Rebuild PointCount=6 Degree=3` 之后：六个控制点，曲线平静多了
::

`Rebuild` 按你要的控制点数和阶数重做一条曲线。点越少，曲线越顺，后面做出的曲面也越轻。`PointsOn` 显示曲线的控制点，可以直接拖；`PointsOff`（或 [[Esc]]）再把它们收起来。

::fig {lang}/sf04/tab.png frame
((1)) 曲线工具页：((2)) `Fillet` 曲线圆角；((3)) `Offset` 偏移曲线；((4)) `Rebuild` 重建曲线；((5)) `CurveBoolean` 曲线布尔运算；((6)) `Project` 投影，把曲线投到曲面上。
mark 503,36,21 1
mark 20,61,18 2
mark 288,61,18 3
mark 557,61,18 4
mark 1094,61,18 5
mark 1124,61,18 6
::

## 从物体上取曲线

::step sf04/contour.png
`Contour` 在物体上切出一组等距的截面线。选中一个球，给一个基点、一个方向和间距：

```
Sphere 0,0,20 20
SelAll
Contour 0,0,0 0,0,1 5
```
::

::step sf04/intersect.png
`Intersect` 在物体相交的地方做出曲线。这里是一个盒子和一根穿过它一角的圆柱：

```
Box -20,-20,0 20,20,0 30
Cylinder 20,20,-5 15 40
SelAll
Intersect
```
::

::tip 闭合和开放
很多命令要问曲线是不是闭合的：`PlanarSrf`、带 `Solid=Yes` 的 `ExtrudeCrv`、`CurveBoolean`。哪条命令不肯收一条曲线，就选中它看属性面板：上面写着曲线闭合与否。一个很小的缺口，多半是某个角点了两次；`Join` 或 `CloseCrv` 能补上。
::

::ai 交给 AI
AI 客户端用同样的行画曲线，比如 `InterpCrv 0,0,0 15,20,0 30,0,0 Enter`。`get_object` 告诉它一条曲线的长度、阶数、控制点数，以及是否闭合。曲线多的时候，它可以写成一个脚本用 `run_script` 运行，或者先用代码算出点，再运行算出来的那些行。
::

::recap 小结
- 每条画线命令都按顺序问点：端点、角点、圆心、半径。
- `Curve` 用控制点，`InterpCrv` 穿过它的点。
- `CurveBoolean`、`FilletCorners`、`Offset`、`Join`、`Trim` 把粗糙的线改成干净的轮廓。
- `Rebuild` 让曲线的点少一些；`PointsOn` 把点显示出来。
- `Contour` 和 `Intersect` 从实体和曲面上取下曲线。
::

**练一练**：画一个钥匙孔的轮廓：`0,20` 处一个半径 10 的圆，一个从 `-5,-20` 到 `5,15` 的矩形。用 `CurveBoolean` 合起来，用 `Fillet` 把底下两个角倒圆（半径 2），再把整个轮廓向外偏移 3。
