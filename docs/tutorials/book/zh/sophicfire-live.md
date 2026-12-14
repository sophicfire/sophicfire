---
book: Sophicfire 教程
chapter: 16
title: Live：修改器、场、克隆
kicker: 形状不算死：一层层叠上去的修改，随时回去改数字
---

::lead
普通的命令做完就定了：扭转一个柱子，柱子就成了扭过的曲面，想改角度只能撤销重来。Live 页的工具把这些操作变成“活的”：物体留着原来的样子（底子），扭转、锥化、弯曲一层层叠在上面，每一层的数字都能回去改、能关掉、能换顺序。场决定一层修改在哪里起作用、起多大作用；克隆器把一个物体排成很多个，再按场一个个调整。
::

::learn 本章你会学到
- 修改器堆栈：`AddModifier`、`EditModifiers`，开关和改数字
- 场：`AddField`，用场给修改器当遮罩
- 克隆器：`Cloner`、`EditCloner`，效果器按序号、按场、随机地改每一个克隆
- 参考副本：几个副本共用一个底子，`MakeUnique` 断开
::

::hero live/hero.png
中间的塔：一个盒子加了扭转和锥化两层修改器。周围一圈：一个小盒子的环形克隆，一个按序号变大的效果器让它们从小到大绕一圈。
::

## Live 页

::hero {lang}/live_window.png frame
选中一个有修改器的物体，运行 `EditModifiers`：属性面板里列出它的修改器，每一层一行，眼睛按钮开关，拖动换顺序，选中的一层下面是它的参数。
::

::step {lang}/live_tab.png frame
Live 页上的按钮：

- ((1)) 修改器：加修改器、编辑修改器、断开参考副本；
- ((2)) 场：加场、编辑场；
- ((3)) 克隆：克隆器、编辑克隆器；
- ((4)) 底面先行的四个工具（第 17 章）；
- ((5)) 运行代码生成器（第 18 章）。

同样的命令也在“工具 > 实时建模”菜单里。
mark 106,82,26 1
mark 278,82,26 2
mark 418,82,26 3
mark 610,82,26 4
mark 770,82,26 5
::

## 修改器堆栈

::fig {lang}/diagram_live_stack.svg
物体留着底子，修改器一层层往上叠；改哪一层，就从那一层往上重算一遍。红色是这一步改动的那一层。
::

::step live/box.png
先做一个 40 × 40 × 160 的盒子：

```
Box -20,-20,0 20,20,0 160
```
::

::step live/twist.png
选中它，加一层扭转，转 90°：

```
AddModifier Type=Twist Degrees=90
```

命令行说 “Twist added as m1”：这一层的名字是 `m1`。没给的参数按物体来定：扭转绕着它的高度方向。
::

::step live/taper.png
再加一层锥化，这一层叠在扭转上面，名字是 `m2`：

```
AddModifier Type=Taper
```
::

::step live/edited.png
回去改第一层，把扭转改成 200°。锥化那一层还在，跟着重算：

```
EditModifiers Layer=m1 Degrees=200
```
::

::step live/off.png
关掉锥化（不删掉，只是不起作用），塔又变回上下一样粗：

```
EditModifiers Layer=m2 On=No
```

`On=Yes` 打开，`Move=0` 把这一层挪到最底下，`Remove` 删掉它，`Base=Yes` 回去编辑底子本身。
::

::tip 能叠哪些修改器
`Bend` 弯曲、`Twist` 扭转、`Taper` 锥化、`Cage` 笼形变形、`Flow` 沿曲线流动、`Shell` 加厚、`Mirror` 镜像、`Repeat` / `RadialRepeat` / `RepeatAlongCurve` 阵列、`Smooth` 光顺、`Fillet` / `Chamfer` 按边名倒角。曲线、曲面、多重曲面、SubD、网格都能加。

移动、旋转、缩放不会动堆栈；别的会改变形状本身的命令会先把堆栈烘焙掉。想自己烘焙时用 `CollapseModifiers`。
::

## 场：修改在哪里起作用

::pair
live/field_ramp_clean.png | 线性场当遮罩：越往上扭得越多
live/field_sphere_clean.png | 球形场当遮罩：只在球里扭，上下两头不动
::

::step live/field_ramp.png
场是空间里每一点的一个值，0 到 1，画成一片点，蓝是 0、红是 1。加一个从底到顶的线性场：

```
AddField Type=Linear Start=0,0,0 End=0,0,160
```

再让它当扭转那一层的遮罩。`#` 后面是场物体的编号，`AddField` 的回答里会写出来（新开一个文件时盒子是 1 号，场是 2 号）：

```
EditModifiers Layer=m1 Mask=#2
```

扭转在场是 0 的地方不起作用，是 1 的地方全部起作用：底部不动，越往上转得越多。
::

::step live/field_sphere.png
换一个球形场，同样当扭转的遮罩，扭转只发生在球里，球的上下都不扭：

```
AddField Type=Sphere Center=0,0,60 Radius=60 Falloff=30
```

`Radius` 是球的外沿，外面全是 0；`Falloff` 是从外沿往里、由 0 升到 1 的那一圈有多宽，再往里全是 1。选中场物体会出现手柄，拖动中心或半径，被遮罩的物体跟着实时变化。
::

::tip 场的种类和叠加
`Sphere` 球、`Box` 盒、`Linear` 线性、`Radial` 绕轴、`Curve` 到曲线的距离、`Object` 到物体的距离、`Noise` 噪波、`Image` 图片亮度。一个场物体里可以叠几层：`EditField Add=Sphere` 再叠一层，默认和下面相乘，`Blend=` 换成加、取大、取小等。“越往右越大、但只在入口附近”就是线性场乘一个球形场。
::

## 克隆器

::hero live/clone_field_clean.png
同一个小方块排成 8 × 4，一个线性场让它们从左到右由小变大。
::

::step live/clone_grid.png
选中一个小方块，做成克隆器：

```
Cloner Mode=Grid CountX=8 CountY=4 SpacingX=20 SpacingY=20
```

源物体被藏起来，克隆是图块实例，几千个也不卡。改源物体，每个克隆跟着变。
::

::step live/clone_field.png
加一个从左到右的线性场，再选中克隆器，加一个“按场”的效果器：

```
AddField Type=Linear Start=-70,0,0 End=70,0,0
EditCloner Add=Field Field=#3 ScaleFrom=0.4 ScaleTo=2
```

新文件里小方块是 1 号，克隆器 2 号，场 3 号。场是 0 的地方克隆缩到 0.4，是 1 的地方放大到 2。
::

::step live/clone_random.png
效果器一层层叠。再加一层随机，每个方块随机转一点：

```
EditCloner Add=Random Seed=3 Rotation=0,0,45
```

`Seed=` 换一个数就是另一种随机。效果器能改位置、旋转、大小、型号、显示与否和颜色；每个效果器都能再接一个场当遮罩。
::

::tip 克隆的排法和烘焙
`Mode=` 有 `Linear` 直线、`Radial` 环形、`Grid` 方格、`Honeycomb` 蜂窝、`Curve` 沿曲线、`Surface` 撒在曲面上、`Object` 放在物体的点或面上。选几个源物体时它们是不同的型号，轮流、随机或按场来用。`BakeCloner As=Objects` 把克隆变成普通物体，克隆器就去掉了。
::

## 参考副本

::pair
live/refs.png | 原物体和两个参考副本，共用一个底子和扭转
live/refs_follow.png | 改原物体的扭转，三个一起变
::

::step
`Copy Reference=Yes` 复制出来的是参考副本：

```
Copy Reference=Yes 0,0,0 -75,0,0 75,0,0 Enter
```

副本和原物体共用底子和已有的修改器层，副本还能在上面加自己的层（同一种窗，有的加了遮阳板，有的拉高了）。改原物体，副本都跟着变。`SelReferences` 选出共用同一个底子的所有物体；`MakeUnique` 让选中的副本断开，成为独立的物体，形状不变。
::

::ai 让 AI 来做
AI 客户端有三个专门的工具：`modifiers`（`op=list | add | set | toggle | move | remove | collapse`）、`fields`（`op=add | set | mask | sample`，`sample` 在给定的点上取场的值）和 `cloners`（`op=add | set | clones | bake`）。`get_object` 列出一个物体的整个堆栈和每层的参数。想改一个形状的数值时，先看它有没有修改器，改那一层的数字，不要重建。
::

::recap 小结
- `AddModifier` 在物体上叠一层修改，底子留着；`EditModifiers Layer=mN` 改数字、开关、换顺序、删除。
- 场是 0 到 1 的值；`EditModifiers ... Mask=#场` 让一层修改只在场大的地方起作用。
- `Cloner` 把物体排成很多个；`EditCloner Add=Index|Field|Random|...` 一层层调整每个克隆。
- 参考副本共用底子；`MakeUnique` 断开。
::

**练一练**：做本章开头那张图。盒子加 `Twist Degrees=135` 和 `Taper` 两层，再做一个 10 × 10 × 24 的小盒子，选中它：

```
Cloner Mode=Radial Count=18 Radius=95
EditCloner Add=Index ScaleFrom=0.5 ScaleTo=1.8
```

做完以后回去把塔的扭转改成 60°，再把克隆的数量改成 30（`EditCloner Count=30`）。
