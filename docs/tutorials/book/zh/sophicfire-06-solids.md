---
book: Sophicfire 教程
chapter: 6
title: 实体
kicker: 封闭的形体：基本体、布尔运算、圆角和倒角、孔、推拉、抽壳
---

::lead
实体是一组封闭的面，有里有外，所以有体积。打印、加工、渲染的都是实体。这一章先做基本实体，用布尔运算组合它们，再做一个小支架：一条轮廓挤出成实体，边倒圆、倒角，再钻两个孔。最后推一个面，把一个盒子挖空。
::

::learn 本章你会学到
- 基本体：`Box`、`Sphere`、`Cylinder`、`Cone`、`Torus`、`Pipe`
- 布尔运算：`BooleanUnion`、`BooleanDifference`、`BooleanIntersection`
- 从轮廓到实体：`ExtrudeCrv Solid=Yes`
- 边：`FilletEdge` 和 `ChamferEdge`
- 孔、面和壁：`RoundHole`、`PushPull`、`Shell`
::

::hero sf06/bracket_3.png
本章的支架：一条 L 形轮廓挤出来，内角倒圆，外边倒角，两个沉头孔。
::

## 基本体

::step sf06/primitives.png
盒子、球、圆柱、圆锥、圆环，还有沿一条曲线的圆管：
::

```
Box 0,0,0 30,30,0 30
Sphere 55,15,15 15
Cylinder 95,15,0 15 30
Cone 135,15,0 15 30
Torus 175,15,8 15 6
InterpCrv 205,0,0 215,15,10 225,0,20 235,15,30 Enter
SelLast
Pipe Flat 4 4 Enter
```

`Cylinder` 和 `Cone` 要底面圆心、半径和高度。`Torus` 要中心、环的半径和管的半径。`Pipe` 沿选中的曲线做一根圆管，给起点和终点的半径；`Flat` 把两头封平。

## 布尔运算

::fig {lang}/sf06/diagram_booleans.svg
两个实体的三种组合。红色是留下的；红虚线是被拿走的。
::

::step sf06/bool_before.png
一个盒子，一根圆柱立着穿过它的一个角：

```
Box 0,0,0 40,40,0 30
Cylinder 40,40,-5 18 40
```
::

::grid4
sf06/bool_before.png | 两个实体
sf06/bool_union.png | `BooleanUnion` 并集：一个实体，两者的外壳
sf06/bool_difference.png | `BooleanDifference` 差集：盒子挖掉圆柱
sf06/bool_intersection.png | `BooleanIntersection` 交集：只留两者都占的地方
::

`BooleanUnion`：两个都选上，运行。`BooleanDifference`：先选要留下的（盒子），运行命令，点要拿掉的（圆柱），按 [[Return]]。`BooleanIntersection` 也这样问。原来的物体被结果替换掉。

## 一个支架

::step sf06/bracket_1.png
画一条立在 XZ 平面里的 L 形轮廓（每个点 y = 0），挤出 40 成为实体。`Solid=Yes` 把两头封上；`DeleteInput=Yes` 删掉原来的曲线：
::

```
Polyline 0,0,0 60,0,0 60,0,8 8,0,8 8,0,40 0,0,40 Close
SelLast
ExtrudeCrv Solid=Yes DeleteInput=Yes 40
```

::step sf06/bracket_2.png
内角倒圆，外侧两条竖边倒角。运行命令，点边，按 [[Return]]：

```
FilletEdge Radius=6
ChamferEdge Distance=3
```

`FilletEdge` 按半径倒圆，`ChamferEdge` 按距离切一个斜面。两者都会剪齐边两侧的面，实体保持封闭。相连的几条边一次选上，它们的圆角就顺着连成一圈。
::

::step sf06/bracket_3.png
`RoundHole` 钻孔：给尺寸和孔头，然后每个孔在面上点一下，按 [[Return]]：
::

```
RoundHole Diameter=8 Depth=Through Direction=Normal Head=Counterbore
```

这里在底板上 `36,20` 和 `50,20` 钻了两个孔。`Head` 也可以是 `Countersink`（沉锥）或 `None`。

## 推拉和抽壳

::step sf06/pushpull.png
`PushPull` 沿法线移动一个面，实体跟着变。运行它，点盒子的顶面，打一个距离：10 把顶面抬高 10，负数往下压。
::

::step sf06/shell.png
`Shell` 把实体挖空。给壁厚，点要开口的面（这里是顶面），按 [[Return]]：

```
Box 0,0,0 50,40,0 30
Shell Thickness=3
```
::

::fig {lang}/sf06/tab.png frame
((1)) 实体工具页：((2)) `BooleanUnion` 布尔并集；((3)) `BooleanDifference` 布尔差集；((4)) `FilletEdge` 边缘圆角；((5)) `ChamferEdge` 边缘倒角；((6)) `Shell` 抽壳；((7)) `RoundHole` 圆孔。
mark 815,37,23 1
mark 22,65,20 2
mark 54,65,20 3
mark 383,65,20 4
mark 416,65,20 5
mark 186,65,20 6
mark 777,65,20 7
::

::tip 封闭了吗？
选中实体，看属性面板：几何一栏写着“Closed”就是封闭的，否则会告诉你是开放的。`ShowEdges` 显示外露边，也就是只有一侧有面的边，实体就是在那里漏的。布尔运算失败，多半是有一个输入不封闭。第 12 章有找缝、补缝的工具。
::

::ai 交给 AI
AI 客户端不用点边和面：`list_edges`、`list_faces` 给出实体的各个部分，名字是固定的，比如 `top`、`side.east`、`side.south|top`；`send_input part=` 把一个按名字找到的部分交给正在等的命令，所以 `FilletEdge`、`ChamferEdge`、`PushPull`、`Shell` 都能按名字做。然后 `get_object` 确认结果是封闭的，并给出体积。
::

::recap 小结
- 基本体：`Box`、`Sphere`、`Cylinder`、`Cone`、`Torus`、`Pipe`。闭合轮廓加 `ExtrudeCrv Solid=Yes` 也是实体。
- `BooleanUnion` 加，`BooleanDifference` 减，`BooleanIntersection` 留下重叠的部分。
- `FilletEdge` 倒圆，`ChamferEdge` 倒斜角，`RoundHole` 钻孔。
- `PushPull` 移动一个面，`Shell` 按壁厚把实体挖空。
::

**练一练**：做一个 80 × 50 × 20 的盒子。四条竖边倒半径 5 的圆角，抽壳，壁厚 2，底面开口；再用一根半径 12 的圆柱和 `BooleanDifference` 在顶面中间开一个圆孔。一个盖子就做好了。
