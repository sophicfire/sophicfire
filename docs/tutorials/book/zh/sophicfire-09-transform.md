---
book: Sophicfire 教程
chapter: 9
title: 变换、阵列、变形
kicker: 移动、复制、旋转、缩放物体；按规律做很多份；弯、扭、锥
---

::lead
大多数模型由几个零件放很多次组成。变换命令把零件放到该在的位置：移动、复制、旋转、缩放、镜像。阵列命令按网格、绕中心或沿曲线做很多份。变形命令整体改变物体的形：扭转、锥化、弯曲。
::

::learn 本章你会学到
- `Move`、`Copy`、`Rotate`、`Scale`、`Mirror`
- 阵列：`Array`、`ArrayPolar`、`ArrayCrv`
- 变形：`Twist`、`Taper`、`Bend`
- 变换页，以及用操作轴变换
::

::hero sf09/arraypolar.png
一张桌子周围十二个座位：一个盒子加 `ArrayPolar`。
::

::fig {lang}/sf09/diagram_transforms.svg
四种基本变换。黑虚线是物体原来的位置，红色是它最后的位置。
::

## 基本变换

它们都作用在选中的物体上，都要你给点：从哪里到哪里，绕哪个中心，沿哪条线翻。

::step sf09/block.png
这一节用的零件：一个 L 形的块，一条轮廓挤出成的实体。
::

```
Polyline 0,0,0 20,0,0 20,8,0 8,8,0 8,20,0 0,20,0 Close
SelLast
ExtrudeCrv Solid=Yes DeleteInput=Yes 25
```

::step sf09/basic.png
从左到右：一个镜像的副本，原件，一个转了 45° 的副本，一个缩到 60 % 的副本。

```
Copy 0,0,0 40,0,0 Enter
SelLast
Rotate 50,10,0 45
Copy 0,0,0 80,0,0 Enter
SelLast
Scale 80,0,0 0.6
Mirror -10,0,0 -10,10,0
```

每次 `Copy` 和 `Mirror` 之前，先选中原件。
::

- `Move` 要一个基点和一个目标点。`Copy` 一样，但原件留着，而且一直问目标点直到按 [[Return]]，所以一次 `Copy` 能放好几份。
- `Rotate` 要一个中心和一个角度（或者一个参考点和第二个点），绕垂直于工作平面的轴转。`Rotate3D` 绕任意轴转。
- `Scale` 要一个基点和一个倍数；`Scale1D`、`Scale2D` 只在一个或两个方向上拉伸。
- `Mirror` 要镜像线上的两点，做出镜像的副本。

## 阵列

::step sf09/array.png
`Array` 把选中的东西按行、列、层复制：先给 X、Y、Z 方向的个数，再给各方向的间距。

```
Cylinder 0,0,0 3 20
SelLast
Array 5 3 1 15 15 Enter
```
::

::step sf09/arraypolar.png
`ArrayPolar` 绕中心复制：中心、个数、要铺满的角度。

```
Box 30,-6,0 42,6,0 8
SelLast
ArrayPolar 0,0,0 12 360 Enter
Cylinder 0,0,0 10 12
```

每一份都跟着位置转，所以座位都朝着桌子。
::

::step sf09/arraycrv.png
`ArrayCrv` 沿曲线复制。选中盒子，运行 `ArrayCrv`，点曲线，打 `Items=12`，按 [[Return]]：
::

```
InterpCrv 0,0,0 40,30,0 80,0,0 120,30,0 Enter
Box -3,-3,0 3,3,0 12
```

各份沿曲线等距排开，并且转着顺应曲线。

## 变形

::grid4
sf09/block.png | （对比：变形之前的块）
sf09/twist.png | `Twist` 扭转：从下到上转 90°
sf09/taper.png | `Taper` 锥化：底部 10，顶部 3
sf09/bend.png | `Bend` 弯曲：轴弯过一个点
::

三个块原来都是 20 × 20 × 80 的盒子 `Box 0,0,0 20,20,0 80`，选中后运行下面其中一行：

```
Twist 10,10,0 10,10,80 90
Taper 10,10,0 10,10,80 10 3
Bend 10,10,0 10,10,80 40,10,80
```

三条命令都先要一根轴（它的两个端点）。然后 `Twist` 要一个角度，`Taper` 要起点和终点的大小，`Bend` 要弯过去的轴必须经过的一点。实体会用足够多的控制点重做，跟得上变形，所以依然光顺。

::fig {lang}/sf09/tab.png frame
((1)) 变换页：((2)) `Move` 移动；((3)) `Copy` 复制；((4)) `Rotate` 旋转；((5)) `Mirror` 镜像；((6)) `Array` 阵列；((7)) `ArrayPolar` 环形阵列；((8)) `Twist` 扭转；((9)) `Bend` 弯曲。
mark 654,42,30 1
mark 29,79,26 2
mark 161,79,26 3
mark 205,79,26 4
mark 293,79,26 5
mark 601,79,26 6
mark 645,79,26 7
mark 820,79,26 8
mark 864,79,26 9
::

::tip 操作轴
在状态栏打开操作轴，选中的物体上就带着箭头、圆弧和小方块。拖箭头沿它移动，拖圆弧旋转，拖方块缩放；拖的时候按住 [[Option]] 是复制。单击箭头（不拖）可以打一个准确的距离。凭眼睛摆东西，这是最快的办法。
::

::ai 交给 AI
AI 客户端按编号选中，运行同样的行：`Move 0,0,0 10,0,5`、`ArrayPolar 0,0,0 12 360 Enter`。阵列要用它算出来的数（由长度算个数，由个数算角度）时，`run_code` 让它先把数算好，再带着这些数运行命令。
::

::recap 小结
- `Move`、`Copy`、`Rotate`、`Scale`、`Mirror`：先选，再给点、角度或倍数。
- `Array` 按网格，`ArrayPolar` 绕中心，`ArrayCrv` 沿曲线。
- `Twist`、`Taper`、`Bend`：先给轴，再给角度、大小或一个点。
- 操作轴用拖动来移动、旋转和缩放。
::

**练一练**：做一段栅栏。画一根柱子（`Box 0,0,0 4,4,0 60`），用 `Array 10 1 1 20 0` 复制成间距 20 的十根。加一根横杆（`Box 0,-1,45 184,5,45 6`），用 `Copy 0,0,0 0,0,-25` 往下复制一根。然后全选，用 `Bend 0,0,0 184,0,0 92,40,0` 把栅栏弯成一道弧。
