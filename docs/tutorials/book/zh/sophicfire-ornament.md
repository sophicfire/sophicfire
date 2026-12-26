---
book: Sophicfire 教程
chapter: 30
title: 花饰：窗花格、拱、线脚
kicker: 用圆规和直尺的步骤画花饰，改的是步骤，不是控制点
---

::lead
哥特窗上的四叶饰、玫瑰窗上转动的花瓣、柱头上的涡卷、檐口的线脚，都是用圆规和直尺一步一步画出来的：先画一个圆，在圆上定几个点，以这些点为圆心再画圆，取它们的交点……Sophicfire 的花饰命令也这样做。每个设计都是一串作图步骤，结果是准确的圆弧和直线；要改，就改步骤里的数（瓣数、宽度、深度），整个设计按步骤重新画一遍。做好的花饰可以铺成图案、裁出形状、包到曲面上、长成实体，用在首饰、产品的镂空面板或者建筑的装饰上。
::

::learn 本章你会学到
- `Tracery`：框（圆、尖拱、矩形）里放一种图案（叶饰、花瓣、鱼鳔、星……）
- `TraceryField` 按对称群铺成图案，`TraceryCut` 用曲线裁
- `TraceryMap` 包到曲面上，`TracerySolid` 长成实体，`TraceryCheck` 查能不能做
- `TraceryDrawing`：作图步骤的图版
- `Arch` 九种拱，`Volute` 涡卷，`Moulding` 线脚
::

::hero ornament/drawing.png
`TraceryDrawing` 画出的图版：左边是作图过程（细红虚线是辅助圆和线，字母是找到的点），右边是做好的转动花瓣玫瑰窗。
::

## 一个设计：Tracery

::pair
ornament/rosette.png | `Tracery Example=Rosette`：十二个半圆，从中心到外圈都朝一个方向转
ornament/foils.png | `Frame=Circle Motif=Foils Count=4 Cusps=Yes`：圆里一圈四叶，带尖
::

::step ornament/rosette.png
花格的命令在 Tracery 工具栏页和“曲线 > 花窗格与拱”菜单里，也可以直接在命令行输入。先看一个现成的例子：

```
Tracery Example=Rosette 0,0,0
```

回话：

```
Petals in a circle (n = 12, bars 3): ... 25 steps, 26 curves
```

圆心是虚线画的辅助线，在 Tracery::Construction 图层上；花格的“棂条”在 Tracery::Bars 上。`Example=` 还有 Window、Panel、Circles6、Mouchettes2、Whirl3、Star5、Fill。
::

::step ornament/foils.png
自己配：

```
Tracery Frame=Circle Motif=Foils Count=4 Cusps=Yes Size=100 BarWidth=6 0,0,0
```

- `Frame`：`Circle` 圆、`Arch` 尖拱（`Lights=2` 下面两个尖窗，上面一个圆窗）、`Rectangle` 矩形
- `Motif`：`Foils` 叶饰（3 到 8 瓣）、`Petals` 转动的花瓣、`Mouchettes` 鱼鳔、`Star` 星、`Polygon` 多边形、`Fill` 一层层填满空隙的相切圆
- `Count` 瓣数，`Size` 大小，`BarWidth` 棂条宽，`Cusps=Yes` 叶饰里长出尖
::

::step ornament/window.png
`Tracery Example=Window`：一个等边尖拱，下面两个尖窗，上面圆窗里一个带尖的四叶饰。棂条从中心线修剪得干干净净：开口向里退半个棂条宽，相邻的叶在尖处交在一点。
::

::tip Tracery 面板
`TraceryPanel` 在右侧打开一个面板：点一张例图就做出一个设计，再选图案、拖滑块，视图里马上跟着变。模型里已有的花格也列在上面，可以选中接着改或者删掉；还能一步一步回放作图过程，查能不能做出来。
::

::tip 改步骤，不改控制点
每个设计都是一个作图步骤的图（TraceryGraph），选项就是它的根。要改瓣数、棂条宽，选中它再用 `Tracery` 的选项（或 `TraceryGraph` 一步一步改），设计按步骤重画，所有弧仍然是准确的圆弧。不要去拖控制点：那样它就不再是“圆规画出来的”了。
::

## 铺成图案，裁出形状

::pair
ornament/field.png | `TraceryField Symmetry=Wallpaper Group=P4m`：一个方形单元铺成 4 × 3 的图案
ornament/cut.png | `TraceryCut Mode=Frame`：用一个圆裁，沿圆加一圈棂条，整块连成一片
::

::step ornament/field.png
先做一个单元，再铺：

```
Tracery Example=Panel 0,0,0
TraceryField Symmetry=Wallpaper Group=P4m CountX=4 CountY=3 0,300,0
```

回话：

```
p4m wallpaper ... 96 copies; 1 piece, 108 openings
```

`Symmetry` 有 `Rotation`（绕中心 n 重，可带镜像，一圈圈往外）、`Wallpaper`（十种平面群：P1、P2、Pm、Pg、Pmm、P4、P4m、P3、P6、P6m）、`Roll`（一条带卷成一圈）和 `Unroll`（反过来）。复制都是转、镜、移，所以图案里还是准确的弧和线，相邻单元共用的边会合并。
::

::step ornament/cut.png
画一条闭合曲线，选中，裁：

```
Circle 150,380,0 130
TraceryCut Mode=Frame
```

`Mode=Frame` 沿曲线加一圈棂条，把每条被切断的中心线接上去，整个仍是一块（`1 piece, 58 openings`）。`Cut` 直接切断，`Whole` 只留完整在里面的单元，`Fade` 让棂条向边（或向一点）渐渐变细直到消失。
::

## 包到曲面上，长成实体

::pair
ornament/map.png | `TraceryMap Mode=Ring`：一条图案带绕圆柱一圈，接缝闭合
ornament/solid.png | `TracerySolid Method=Steps`：玫瑰窗长成两级台阶的实体
::

::step ornament/map.png
图案（铺好的，也可以是裁过的）选中，再选一个曲面：

```
Cylinder 400,0,0 150 220
TraceryMap Mode=Ring
```

`Ring` 把整数个单元绕闭合的曲面（圆柱、旋转面）一圈，接缝闭合，`Rims=Yes` 带上下两条边。`Fit` 把图案的范围铺满整个曲面。灯罩、手镯、圆柱的装饰带都这么做。
::

::step ornament/solid.png
```
Tracery Example=Rosette 0,0,0
TracerySolid Method=Steps Steps=2 Height=6
```

回话：

```
steps: 2 rings of 3 rising ... closed, 1 piece, volume 2.801e+04
```

`Method=Steps` 是一圈圈退进、一级级升高的台阶，全是准确的弧和线；`Sweep` 沿棂条扫一个截面（平、斜、圆、槽、脊，或一种线脚）；`SDF` 用距离场做成圆润的一整块。
::

::step
`TraceryCheck` 加 `Use=Jewellery` 查能不能铸造：最细的丝对比 `MinWire`、最小的孔、尖角、是不是一整块，还有体积和重量。`Use=Panel` 按激光或铣刀切割查：最窄的筋、刀具直径进不去的缝、刀会倒圆的内角、开孔率。
::

## 图版：TraceryDrawing

::step ornament/drawing.png
```
TraceryDrawing File=rosette.png Width=2400
```

不带 `Target=` 时用最后做的那个花饰。左边是作图过程：辅助圆和线是细红虚线，大圆只画用到的一段，点按顺序标 A、B、C……，新的圆心标 a、b、c……，下面的图例说每个字母是哪一步找到的；右边是做好的花饰。`Stage=` 只画到某一步，用来一步步讲解作图过程。
::

## 拱、涡卷、线脚

::hero ornament/arches.png
`Arch Type=All Span=100`：同样 100 的跨度，九种拱：半圆、等边尖拱、锐尖拱、钝尖拱、弓形、三心、五心、葱形、都铎。
::

::step
```
Arch Type=All Span=100 0,0
```

每一种都按它的几何作法画：回话说矢高和由几段弧组成，例如：

```
three-centred, span 100, rise 33.3333,
3 arcs (tangent at 2 joints)
```

`Type=` 只画一种。
::

::pair
ornament/volute.png | `Volute Turns=3 Radius=80 Eye=10`：三圈，十二段四分之一圆弧相切地收进涡眼
ornament/moulding.png | `Moulding Profile=cornice` 和 `Profile=base`：檐口和柱础的线脚截面
::

::step ornament/volute.png
```
Volute Turns=3 Radius=80 Eye=10 0,0
```

和 `Tracery` 一样，它也是一个作图步骤的图，可以用 `TraceryGraph` 改。
::

::step ornament/moulding.png
```
Moulding Profile=cornice Module=10 0,0
Moulding Profile=base Module=10 80,0
```

线脚由一个个线脚单元（平线、带、斜面、凸圆、凹圆、正反波纹、圆环、凹弧）按模数从下往上叠成一条闭合曲线。`Stack=` 自己叠；`Path=` 给一条曲线的 id，截面就沿它扫成实体（檐口、家具边、戒指边）。
::

::ai 让 AI 来做
`get_guide topic=tracery` 是写给 AI 的花饰方法：按作图步骤改，不动控制点。AI 先用 `Tracery`、`TraceryField` 的选项做，再 `TraceryCheck` 查能不能做；结果都是可以重放的命令。
::

::recap 小结
- 设计：`Tracery Frame= Motif= Count= ...`，或 `Example=`；它是一串作图步骤，改选项就按步骤重画。
- 图案：`TraceryField`（旋转、壁纸群、卷、展），`TraceryCut`（Cut、Frame、Whole、Fade）。
- 用起来：`TraceryMap` 包到曲面上，`TracerySolid` 长成实体，`TraceryCheck` 查铸造或切割。
- 图版：`TraceryDrawing`；拱：`Arch`；涡卷：`Volute`；线脚：`Moulding`。
::

**练一练**：做一个圆框、五瓣、带尖的叶饰（`Count=5 Cusps=Yes`），用 `TraceryField Symmetry=Rotation Count=6` 绕中心铺一圈，再用 `TracerySolid Method=Steps` 长成实体，最后 `TraceryCheck Use=Jewellery Metal=Silver` 看它能不能铸造。
