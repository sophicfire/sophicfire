---
book: Sophicfire 教程
chapter: 20
title: SDF：用部件拼出圆滑的形体
kicker: 球、方块、圆环像积木一样并、减、交，接缝处想多圆就多圆
---

::lead
SDF（有向距离场）物体不是由曲面拼起来的，而是由一组部件算出来的：每个部件是一个简单形状（球、方块、圆柱、圆环……），按顺序和前面的结果做并、减或交。每一次合并都能带一个 `Blend`：两个形状交接的地方自动长出一个圆滑的过渡，半径想多大就多大。部件随时能改大小、位置和运算，形体跟着重算。做完以后可以转成网格、SubD 或 NURBS 多重曲面。
::

::learn 本章你会学到
- `SDFNew` 和 `SDFAdd`：开始一个 SDF 物体，加部件
- 并、减、交，和 `Blend` 圆滑过渡
- `SDFEdit`：回去改某一个部件
- `SDFRegion`：只在一个地方把 SDF 的形状揉进普通物体
- `SDFToMesh`、`SDFToNURBS`：转成普通物体
::

::hero sdf/hero.png
一个方块、一个球、一个被挖掉的球、一个圆环，四个部件。方块和上面的球之间是 Blend=10 的圆滑过渡，底下的圆环和方块之间是 Blend=3。
::

## SDF 页

::step {lang}/sdf_tab.png frame
SDF 页上的按钮：

- ((1)) 新建 SDF 物体、加部件、编辑部件、推拉部件的面；
- ((2)) SDF 区域：把 SDF 的形状揉进别的物体；
- ((3)) 把封闭的网格、SubD、实体变成 SDF 物体；
- ((4)) 转成网格（或 SubD、NURBS），转成 NURBS 多重曲面。
mark 138,82,26 1
mark 298,82,26 2
mark 362,82,26 3
mark 458,82,26 4
::

::fig {lang}/diagram_sdf_ops.svg
同样两个部件的四种合法（侧面看）：并的接缝是硬的；带 Blend 的并在接缝处长出圆角；减把球挖掉；交只留两者都有的部分。
::

::tip 这一章的显示
SDF 物体用浅灰的 Balloon 显示来拍：圆滑过渡没有边，Pen 显示画不出来。转成 NURBS 的那张用回 Pen，好看清曲面片。
::

## 加部件：并、过渡、减

::step sdf/box.png
`SDFNew` 开始一个新的 SDF 物体，带第一个部件。一个边长 40、中心在 (0,0,20) 的方块：

```
SDFNew Shape=Box 0,0,20 40
```

方块、球、圆柱以给的点为中心；胶囊和圆锥立在给的点上。
::

::step sdf/union.png
选中这个 SDF 物体，加一个球，`Op=Union` 并上去，`Blend=0` 表示接缝是硬的：

```
SDFAdd Shape=Sphere Op=Union Blend=0 0,0,42 17
```
::

::step sdf/blend.png
回去把球这个部件的过渡改成 10。部件从 0 开始数，方块是 0 号，球是 1 号：

```
SDFEdit Part=1 Blend=10 Enter
```

球和方块之间长出一个半径约 10 的圆角，方块的顶面也被带着微微隆起。过渡写在后加进来的部件上，说的是“它和前面的结果怎么接”。
::

::step sdf/subtract.png
再加一个球，`Op=Subtract`，从角上挖掉一块，挖出来的边也带一点圆角：

```
SDFAdd Shape=Sphere Op=Subtract Blend=4 20,-20,40 15
```
::

::step sdf/torus.png
最后在底下并一个圆环，像一圈底座：

```
SDFAdd Shape=Torus Op=Union Blend=3 0,0,0 26
```
::

::tip 更多运算和过渡样式
`Op=` 还有 `Intersect`（交）、`Push`（把表面推开一点，像手指按进软泥）、`Emboss`（像图章压出的凸字）、`Deboss`（凹字）。`Style=` 决定过渡的样子：`Round` 圆角（默认）、`Chamfer` 45° 的斜面、`Stairs` 一级级的台阶。`SDFPushPull` 在视图里直接拖一个部件的面：方块的面沿法线走，对面不动。
::

## SDF 区域：只在一处起作用

::pair
sdf/region_before.png | 一个普通的长方体，和顶面上一个 SDF 球
sdf/region.png | SDFRegion 之后：球圆滑地长进长方体，其他地方一点没变
::

::step sdf/region.png
有时只想在一个普通物体的某一处借用 SDF 的圆滑：先画一个长方体，再在它的顶面中心放一个 SDF 球：

```
Box -40,-30,0 40,30,0 16
SDFNew Shape=Sphere 0,0,16 12
```

同时选中长方体和 SDF 球（要改的物体和提供形状的 SDF 物体），运行：

```
SDFRegion Blend=4 MaxDepth=14 Enter
```

长方体上多了一层 `SdfRegion` 修改器：球的形状以 Blend=4 的圆角长进它的顶面，只有 `MaxDepth` 范围以内的点会动，范围以外完全不变。这一层是活的：移动或编辑那个 SDF 球，长方体跟着重算。图里已经把球藏起来了。
::

## 转成普通物体

::pair
sdf/hero.png | SDF 物体
sdf/nurbs.png | SDFToNURBS 之后：约 500 片曲面拼成的封闭多重曲面
::

::step sdf/nurbs.png
SDF 物体显示成网格，但它自己的形状是由部件算出来的。要交给别的命令、导出，或者交给只认 NURBS 的软件时，转成普通物体：

```
SDFToNURBS Keep=None Quads=500 Enter
```

它先在形体上铺四边形，再拟合一张 SubD，每个四边形一片 NURBS 曲面，拼起来是一个封闭的多重曲面。回答里会给出和原形体的最大、平均偏差，以及两者的体积。`SDFToMesh` 得到普通网格（`Output=SubD` 或 `NURBS` 也可以）。原来的 SDF 物体保留。
::

::tip 从现有物体开始
`SDFFromObjects` 把封闭的网格、SubD 或实体采样成一个 SDF 物体，之后就能和别的部件圆滑地拼在一起。`Cells=` 是最长边上的格子数，越大越细。
::

::ai 让 AI 来做
SDF 很适合 AI：每个部件就是一个形状、一个点、一个尺寸、一个运算，写成命令行很直接，改起来只要 `SDFEdit Part=N` 改一个数。`get_object` 列出 SDF 物体的部件树；`get_guide topic=sdf` 讲怎样用部件组织一个形体。需要和普通 NURBS 物体配合时，用 `SDFRegion` 或 `SDFToNURBS`。
::

::recap 小结
- `SDFNew` 开始，`SDFAdd` 加部件；每个部件一个 `Op`（并、减、交……）和一个 `Blend`。
- `SDFEdit Part=N` 回去改任何一个部件，形体跟着重算。
- `SDFRegion` 让 SDF 的形状只在一处长进普通物体，范围外不变。
- `SDFToMesh`、`SDFToNURBS` 转成普通物体，原来的 SDF 保留。
::

**练一练**：做一个门把手。`SDFNew Shape=Capsule` 立一根胶囊，`SDFAdd Shape=Sphere Op=Union Blend=6` 在顶上并一个大一点的球，`SDFAdd Shape=Cylinder Op=Subtract` 在球上横着挖一个孔。试着把第一个球的 `Blend` 从 6 改到 15，看颈部怎样变粗。
