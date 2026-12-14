---
book: Sophicfire 教程
chapter: 5
title: 曲面
kicker: 从曲线到曲面：挤出、放样、旋转、扫掠、网格曲面，再做圆角、偏移，初看光顺
---

::lead
NURBS 曲面像一张有弹性的薄膜，蒙在曲线上。很少一个点一个点地造曲面：画几条曲线，让命令把曲面铺上去。用哪条命令，看曲线是什么：要推的轮廓、要穿过的截面、要转的轮廓、一个截面加一条路径，还是一整张曲线网。这一章每种做一次，再用圆角把两张面接起来，看看它们顺不顺。
::

::learn 本章你会学到
- 从曲线到曲面的五种办法：`ExtrudeCrv`、`Loft`、`Revolve`、`Sweep1`、`NetworkSrf`
- 带洞的平面：`PlanarSrf`
- 曲面工具页：`FilletSrf`、`BlendSrf`、`OffsetSrf`、`Rebuild`
- 看光顺：`Zebra` 和 `CurvatureAnalysis`
::

::hero sf05/revolve_2.png
一条轮廓转出来的杯子：本章五种曲面之一。
::

::fig {lang}/sf05/diagram_surfaces.svg
五种办法里的四种。黑色是你画的曲线，红色是命令用它做出来的东西。
::

## 挤出

::pair
sf05/extrude_1.png | 用 `InterpCrv` 在地上画一条波浪线
sf05/extrude_2.png | `ExtrudeCrv 30`：同一条波浪线笔直往上推 30
::

```
InterpCrv 0,0,0 20,10,0 40,-10,0 60,10,0 80,0,0 Enter
ExtrudeCrv 30
```

`ExtrudeCrv` 作用在选中的曲线上，沿工作平面的 Z 方向推。闭合曲线加上 `Solid=Yes`，两头封上，就是一个实体（第 6 章这样做）。

## 放样

::pair
sf05/loft_1.png | 四个高低大小不同的圆
sf05/loft_2.png | `Loft`：一张曲面依次穿过四个圆
::

```
Circle 0,0,0 15
Circle 0,0,20 22
Circle 0,0,45 10
Circle 0,0,60 14
SelAll
Loft Enter
```

`Loft` 让一张曲面按你选的顺序穿过各个截面。截面的形状和大小可以不同，但方向要一致、接缝要对齐，否则曲面会扭。提示里的选项（`Straight`、`Loose`、`Closed`）改变截面之间曲面怎么走。

## 旋转

::pair
sf05/revolve_1.png | 杯子的轮廓：一小段底和一段弯的杯壁，组合成一条线
sf05/revolve_2.png | 绕 Z 轴 `Revolve` 一整圈
::

```
Polyline 0,0,0 30,0,0 30,0,4 Enter
InterpCrv 30,0,4 34,0,25 40,0,50 Enter
SelAll
Join
Revolve 0,0,0 0,0,10 360
```

`Revolve` 先要轴上的两点，再要角度。在前视里、轴的一侧画轮廓：跨过轴的部分转起来，曲面会穿过自己。

## 扫掠

::pair
sf05/sweep_1.png | 一条路径曲线，起点上立着一个圆
sf05/sweep_2.png | `Sweep1`：圆沿着路径走一遍
::

截面要横着立在路径上。在一张竖着的工作平面上画它：

```
InterpCrv 0,0,0 30,20,10 60,0,20 90,20,30 Enter
CPlane Vertical 0,0,0 -20,30,0
Circle 0,0 6
CPlane World Top
```

然后运行 `Sweep1`，点路径，点截面，按两次 [[Return]]（一次表示截面选完，一次接受选项）。`Sweep2` 用两条路径做同样的事，适合宽度会变的截面。

## 网格曲面和平面

::pair
sf05/network_1.png | 五条曲线：两条沿 X，三条沿 Y，互相交叉
sf05/network_2.png | `NetworkSrf`：一张曲面穿过整张网
::

```
InterpCrv 0,0,0 30,0,10 60,0,0 Enter
InterpCrv 0,60,0 30,60,-8 60,60,0 Enter
InterpCrv 0,0,0 0,30,15 0,60,0 Enter
InterpCrv 60,0,0 60,30,5 60,60,0 Enter
InterpCrv 30,0,10 30,30,20 30,60,-8 Enter
SelAll
NetworkSrf
```

`NetworkSrf` 最灵活：两个方向的曲线，每条都和另一方向的曲线相交。只有四条边的时候，`EdgeSrf` 更简单。

::step sf05/planar.png
`PlanarSrf` 填满闭合的平面曲线。一条曲线在另一条里面，就成了洞：

```
Rectangle 0,0,0 60,40,0
Circle 30,20,0 10
SelAll
PlanarSrf
```
::

## 修改曲面

::step sf05/offset.png
`OffsetSrf` 沿法线方向在一定距离处复制一张曲面。把网格曲面偏移 6：

```
OffsetSrf 6
```
::

::pair
sf05/fillet_1.png | 两张成角度相交的平面
sf05/fillet_2.png | `FilletSrf Radius=8`：两者之间一个圆角，两张面都剪到圆角为止
::

```
Plane 0,0,0 60,40,0
CPlane Vertical 0,30,0 60,30,0
Plane 0,-10 60,30
CPlane World Top
FilletSrf Radius=8
```

运行 `FilletSrf` 后，在靠近圆角要做的地方先点第一张面，再点第二张。两张面不相碰时，改用 `BlendSrf`：用一张光顺的面把两条边搭起来。

::fig {lang}/sf05/tab.png frame
((1)) 曲面工具页：((2)) `FilletSrf` 曲面圆角；((3)) `BlendSrf` 混接曲面；((4)) `OffsetSrf` 偏移曲面；((5)) `Rebuild` 重建曲面；((6)) `CurvatureAnalysis` 曲率分析。
mark 587,36,21 1
mark 20,62,18 2
mark 173,62,18 3
mark 234,62,18 4
mark 509,62,18 5
mark 1120,62,18 6
::

## 顺不顺

::pair
sf05/zebra.png | `Zebra` 斑马纹：曲面上映出黑白条纹。条纹顺，曲面就顺
sf05/curvature.png | `CurvatureAnalysis Style=Mean`：红色是弯得最厉害的地方，蓝色是最平的地方
::

选中曲面，运行 `Zebra`；条纹在着色视图里显示。条纹上的折角就是曲面上的折角。`ZebraOff` 关掉。分析在第 12 章细讲。

::tip 曲线少而干净
曲面会带上曲线的每一处抖动。放样或做网格曲面之前，用 `PointsOn` 看看曲线：哪一条的控制点比别的多得多，先 `Rebuild` 它。轻的曲线做出轻而顺的曲面，后面用起来也快。
::

::ai 交给 AI
AI 客户端用同样的办法做曲面：一行一行画出曲线，按编号选中，再运行 `Loft`、`NetworkSrf` 等等。要等曲线的命令（`Sweep1` 的路径和截面），用 `send_input object={"id": …}` 一条条给，然后 `send_input key=Enter`。`get_object` 报告结果的大小和控制点数，`screenshot` 让它看见结果。
::

::recap 小结
- 要推的轮廓：`ExtrudeCrv`。要穿过的截面：`Loft`。要转的轮廓：`Revolve`。截面沿路径：`Sweep1` / `Sweep2`。一张曲线网：`NetworkSrf`。闭合的平面曲线：`PlanarSrf`。
- `FilletSrf` 在两张面之间倒圆角，`BlendSrf` 搭一个缺口，`OffsetSrf` 做平行的副本。
- `Zebra` 和 `CurvatureAnalysis` 显示曲面有多顺。
::

**练一练**：做一个灯罩。画三个圆：高 0 处半径 30，高 25 处半径 22，高 45 处半径 12。放样，再把曲面向里偏移 1.5。用 `Zebra` 看看它，然后用 `Straight` 选项再放样一次，比较两者。
