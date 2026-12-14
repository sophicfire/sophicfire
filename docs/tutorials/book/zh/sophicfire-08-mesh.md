---
book: Sophicfire 教程
chapter: 8
title: 网格
kicker: 由小平面拼成的形：从 NURBS 生成，减轻、理顺，合并，补洞
---

::lead
网格是由许多小平面（三角形和四边形）在角点处拼起来的形。它只是曲面形的近似，但简单，几乎所有别的程序都读得懂：3D 打印机、游戏引擎、渲染器、扫描仪。在 Sophicfire 里，网格来自 NURBS 的转换、导入的文件，以及一些生成器。这一章把一个球转成网格，让它更轻、更整齐，合并两个网格，再把一个开口的网格补上。
::

::learn 本章你会学到
- NURBS、网格和 SubD：各管什么
- `Mesh`：从曲面和多重曲面生成网格
- `ReduceMesh` 和 `QuadRemesh`：面更少，面更好
- `MeshBooleanUnion` 和其他网格布尔运算
- 洞：用 `ShowEdges` 找，用 `FillMeshHoles` 补
::

::hero sf08/mesh_quad.png
一个球转成网格，再重新布成均匀的四边面。
::

::fig {lang}/sf08/diagram_kinds.svg
三种形。NURBS 是精确的；网格全是平面；SubD 是一个粗笼子显示成光顺的样子。
::

三种可以互相转：`Mesh` 把 NURBS 变成网格，`ToSubD` 把网格变成 SubD，`ToNURBS` 把 SubD 变成 NURBS。往网格转总能转；从网格转回来，得到的是一块块平面拼的 NURBS，所以开始用的 NURBS 或 SubD 要留着。

## 从 NURBS 到网格

::step sf08/mesh_coarse.png
选中一个球，运行 `Mesh`：
::

```
Sphere 0,0,20 20
SelAll
Mesh Quality=Coarse DeleteInput=Yes Enter
```

`Quality` 设网格贴合曲面的程度：`Coarse` 粗、`Medium` 中、`Fine` 细。越细越光滑，也越重。`DeleteInput=Yes` 用网格替换球；不写它，原来的球会留在网格旁边。

## 更轻，更整齐

::pair
sf08/mesh_reduced.png | `ReduceMesh Percent=25`：面只剩四分之一，形不变
sf08/mesh_quad.png | `QuadRemesh TargetQuadCount=300`：一张由均匀四边面组成的新网格
::

```
ReduceMesh Percent=25 Enter
QuadRemesh TargetQuadCount=300 Output=Mesh DeleteInput=Yes Enter
```

`ReduceMesh` 在形允许的地方去掉面。`QuadRemesh` 在形上重新铺一张全新的网格，四边面顺着形的走向排；用 `Output=SubD` 则做成 SubD，这是把扫描或导入的网格变成可以塑形的东西的常用办法。

## 网格布尔运算

::step sf08/mesh_union.png
一个盒子和一个球，都转成网格，再合并：
::

```
Box -15,-15,0 15,15,0 30
Sphere 15,15,30 14
SelAll
Mesh Quality=Coarse DeleteInput=Yes Enter
SelAll
MeshBooleanUnion
```

`MeshBooleanDifference`、`MeshBooleanIntersection`、`MeshBooleanSplit` 和第 6 章的实体布尔运算用法一样。网格必须是封闭的。

## 开口的网格和洞

::pair
sf08/open_mesh.png | 一个旋转出来再转成网格的杯子。`ShowEdges` 标出它的外露边：杯口是开的
sf08/filled.png | `FillMeshHoles FillOuter=Yes`：开口用三角形补上
::

```
Polyline 0,0,0 25,0,0 25,0,4 Enter
InterpCrv 25,0,4 28,0,25 34,0,45 Enter
SelAll
Join
SelAll
Revolve 0,0,0 0,0,10 360 DeleteInput=Yes
SelAll
Mesh Quality=Coarse DeleteInput=Yes Enter
SelAll
ShowEdges Keep=Yes Enter
SelAll
FillMeshHoles FillOuter=Yes
```

外露边只有一侧有面。有外露边的网格是开放的：它没有“里面”，所以打印不了，网格布尔运算也不收。`FillMeshHoles` 补上它找到的每一个洞。只有一个开口的网格会把这个开口当成外边界，所以要 `FillOuter=Yes` 才会把它也补上。

::fig {lang}/sf08/tab.png frame
((1)) 网格工具页：((2)) `Check` 检查物件，报告物体有什么问题；((3)) `FillMeshHole`，一次补一个洞；((4)) `Mesh`；((5)) `MeshBooleanUnion` 网格布尔并集；((6)) `QuadRemesh`；((7)) `ReduceMesh`。
mark 866,34,17 1
mark 17,55,15 2
mark 117,55,15 3
mark 395,55,15 4
mark 546,55,15 5
mark 1151,55,15 6
mark 1176,55,15 7
::

::tip 数一数面
选中网格看属性面板：上面有面数。屏幕上看的大多数形，几千个面就足够了；一百万个面的网格会让一切都慢下来。`ReduceMesh` 用 `FaceCount=` 可以定一个准确的面数。
::

::ai 交给 AI
AI 客户端用同样的命令转换和修补网格。`get_object` 报告网格的面数、顶点数和是否封闭；`check` 列出有什么问题（外露边、翻折的面）以及该运行什么。`export` 把结果写成打印机或其他程序要的文件（第 13 章）。
::

::recap 小结
- 网格是一块块平面：简单、近似、到处都读得懂。
- `Mesh` 从 NURBS 生成网格；`Quality` 设贴合程度。
- `ReduceMesh` 减轻网格，`QuadRemesh` 用四边面重布（或做成 SubD）。
- `MeshBooleanUnion` 等组合封闭的网格。
- `ShowEdges` 找洞，`FillMeshHoles` 补洞（只有一个开口时加 `FillOuter=Yes`）。
::

**练一练**：做一个圆环（`Torus 0,0,0 20 6`），用 `Fine` 质量转成网格，在属性面板里看它的面数。把它减到 20 %，凑近比较两者。再用 `Output=SubD` 对它做 `QuadRemesh`，按 [[Tab]] 把结果切到方块模式。
