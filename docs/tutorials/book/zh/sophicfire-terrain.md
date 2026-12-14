---
book: Sophicfire 教程
chapter: 26
title: 地形和 OSM：先有场地，再放房子
kicker: 等高线、测量点、地图文件，都能变成一块可以继续捏的地
---

::lead
建筑总是落在一块地上。Sophicfire 的地形（terrain）是一张规则的高度网格：每个格点一个高度，可以从等高线、测量点或一张灰度图生成，生成后还能像捏泥一样升、降、抹平、整平，再在上面撒树和人。周边的房子和道路可以从一份 OpenStreetMap 地图文件导进来，按层数长出高度。本章做一块山坡，给房子整一块平台，再导入一片街区。
::

::learn 本章你会学到
- “地形”页（Terrain）的九个按钮
- `TerrainFromContours`、`TerrainFromPoints`：从等高线和测量点生成地形
- `TerrainFlatten`：给房子整一块平台，四周按坡度接回原地面
- 雕刻、上色、撒树的画笔：`TerrainSculpt`、`TerrainPaint`、`ScatterBrush`
- `ImportOSM`：导入地图文件里的房子、道路、水面和绿地
::

::hero terrain/house.png
一片山坡（五条等高线生成），坡上整出一块平台，平台上放一个房子的体块。
::

## 地形页

::fig {lang}/terrain/terrain_tab.png frame
“地形”页（英文界面叫 Terrain）在“网格工具”页后面。网格菜单 > 地形里有同样的命令。
::

::step
从左到右：

- **生成**：`Terrain`（一块平地，点两个角）、`TerrainFromHeightmap`（灰度图）、`TerrainFromContours`（等高线）、`TerrainFromPoints`（测量点）
- **修改**：`TerrainSculpt`（画笔升、降、抹平……）、`TerrainFlatten`（按曲线整平）、`TerrainPaint`（画上草、路、水的颜色）
- **交出去**：`TerrainToMesh`（变成普通网格），`ScatterBrush`（画笔撒树和人）
::

::tip 单位用米
地形一般以米为单位。新文件是毫米时，先运行 `Units Meters`：命令行会说有多少物体被缩放（空文件是 0 个）。本章的数字都是米。
::

## 从等高线生成

::pair
terrain/contours.png | 五条等高线，各在自己的高度：0、7、14、21、28 m
terrain/from_contours.png | `TerrainFromContours`：140 × 100 m 的地形，1 m 一格
::

::step terrain/contours.png
等高线就是放在各自高度上的曲线。这里用椭圆当等高线，每条给一个 z：

```
Ellipse 0,0,0 70,0,0 0,50,0
Ellipse 4,3,7 58,3,7 4,41,7
Ellipse 8,6,14 48,6,14 8,32,14
```

（再加两条，在 21 和 28 m。）从测绘图导入的等高线也一样，只要每条都在它的高度上。
::

::step terrain/from_contours.png
选中全部等高线，运行：

```
TerrainFromContours Resolution=1
```

回话：

```
Terrain made from 5 contours: 140.00 m x 100.00 m, 141 x 101 points
```

`Resolution` 是格子的边长（米），越小越细，也越重。等高线之间的高度是插值出来的，所以坡是连续的。
::

## 给房子整一块平台

::hero terrain/flatten.png
`TerrainFlatten` 在曲线里整出一块 6 m 高的平地，四周按 30° 的坡接回原来的地面。
::

::step
平台的形状用一条闭合曲线画，它的高度就是平台的高度：

```
Rectangle -46,-26,6 -16,2,6
```

选中地形，运行下面的命令，再点这条矩形：

```
TerrainFlatten Transition=Slope Slope=30
```

回话说平台以 30° 的坡接回了地面。

`Transition` 决定平台怎么接回地面：`Slope` 按给定的坡度放坡，`Blend` 在给定的宽度里过渡。曲线也可以是开放的，再给一个宽度：那就是在坡上压出一条路。
::

::step terrain/house.png
平台做好，房子的体块直接放在 6 m 上：

```
Box -42,-22,6 -20,-2,6 7
```

想让体块变成有楼板、墙、窗的房子，见第 29 章的 `BuildingFromMass`。
::

## 从测量点生成

::pair
terrain/points.png | 十一个测量点，高度 2 到 24 m
terrain/from_points.png | `TerrainFromPoints`：60 × 50 m，点和点之间的高度插值出来
::

::step terrain/from_points.png
测量点可以用 `Point x,y,z` 一个个输入，也可以从测量文件导入。选中全部点：

```
TerrainFromPoints Resolution=1
```

回话：

```
Terrain made from 11 points: 60.00 m x 50.00 m
```

地形的范围就是这些点的范围。
::

::step
其他两种：

- `Terrain`：点两个角，做一块平地（`Height=` 给一个高度），然后再雕刻。
- `TerrainFromHeightmap`：从一张灰度图（PNG、JPG、16 位 TIFF）生成，黑低白高；先选图，再点左下角，范围和最低、最高的高度在选项里。
::

## 画笔：雕刻、上色、撒树

::step
这三个命令都是在视图里拖动的画笔：

- `TerrainSculpt`：选中地形，回车，然后在地形上拖。画笔有 `Raise` 升、`Lower` 降、`Smooth` 抹平、`Flatten` 压平到起笔处的高度、`Level` 压到给定的高度、`Noise` 加起伏。按住 Shift 反着来（升变降），`[` 和 `]` 改笔的大小。
- `TerrainPaint`：在地形上画草地、土、路、水或自定的颜色（`Color=` 的 Grass、Soil、Road、Water、Custom）；颜色随文件保存，但变成普通网格时不带走。
- `ScatterBrush`：在网格或地形上画出“这里多种树、多站人”的密度，按密度撒下树和人。回话会数出来，例如 17 棵树、36 个人。`Seed=` 换一种随机。
::

::step
要交给其他程序（或做 3D 打印），`TerrainToMesh` 把地形变成普通网格。
::

::tip 等高线回来
做完的地形，想要等高线图：`Contour` 目前对地形网格不起作用（会说 Nothing to contour）；先 `TerrainToMesh` 再 `Contour`，或者保留做地形用的原始等高线。
::

## 导入一片街区：ImportOSM

::hero terrain/osm.png
一份小地图文件导入后：五栋房子按层数长高，两条路、一片水、一块绿地各在自己的图层上。
::

::step
OpenStreetMap 的 `.osm` 文件可以从它的网站导出。文件菜单 > 导入 OpenStreetMap 地图…，或输入：

```
ImportOSM Clip=None StoreyHeight=3 DefaultLevels=3 "site.osm"
```

回话：

```
Imported 5 buildings, 2 roads, 1 water and 1 green areas (10 objects)
```

房子有层数的按层数乘 `StoreyHeight` 长高，没有的按 `DefaultLevels`。它们分在 Buildings、Roads、Road Areas、Water、Green 五个图层上。
::

::step
- `Clip=Radius Radius=250` 只取模型原点周围 250 m 以内的；`Clip=Box Width= Depth=` 取一个矩形范围。
- 第一次导入时，模型记下地图的经纬度，原点就是那一点；之后再导入同一片地方，会对上。
- 这个命令只读你给的文件，不会去网上取地图。它写入的是整块数据，所以属于“完全”权限：AI 客户端在“建模”权限下不能调用它（见第 33 章）。
::

::ai 让 AI 来做
AI 客户端照样用 `run_command` 跑这些命令；画笔命令需要拖动，AI 改用 `TerrainFlatten` 和 `Terrain` 的选项来做。让 AI 先 `get_scene` 看地形的范围和高度，再在上面放体块，房子就不会悬空或埋在地里。
::

::recap 小结
- 生成：`TerrainFromContours`（等高线）、`TerrainFromPoints`（测量点）、`TerrainFromHeightmap`（灰度图）、`Terrain`（平地）。
- 平台：一条闭合曲线放在平台的高度上，`TerrainFlatten Transition=Slope Slope=30`。
- 画笔：`TerrainSculpt`、`TerrainPaint`、`ScatterBrush`；Shift 反向，`[ ]` 改大小。
- 街区：`ImportOSM`，按层数长高，分五个图层；只读本地文件。
::

**练一练**：画三条等高线（0、5、10 m），生成地形；在坡中间整一块 20 × 15 m、高 5 m 的平台，`Slope=20`；再在平台上放一个 12 m 高的盒子。
