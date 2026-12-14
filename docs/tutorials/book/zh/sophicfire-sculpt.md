---
book: Sophicfire 教程
chapter: 19
title: 雕刻
kicker: 像捏泥一样：堆、刻、鼓、拽、抹，每一笔一步撤销
---

::lead
有的形状不适合用点和线来定：一块石头的起伏、一个把手被手指按出的凹、一个角色的眉骨。Sculpt 模式让你像捏泥一样在物体上直接涂抹：泥刷往上堆，刻刷划出一道槽，鼓刷让一片鼓起来，拽刷抓住一块拉出去，抹刷把它们揉顺。网格、SubD、曲面都能雕；雕完以后可以用四边形重拓扑得到干净的 SubD，再接着用别的命令。
::

::learn 本章你会学到
- 准备一个适合雕刻的网格：`VoxelRemesh`
- `Sculpt` 模式和常用笔刷：泥、刻、鼓、拽、抹
- 半径、强度、对称；遮罩保护不想动的地方
- `QuadRemesh`：把雕好的网格变成整齐的四边形 SubD
::

::hero sculpt/hero.png
一个球雕出来的小怪物：泥刷堆出眉骨，刻刷划出嘴，鼓刷让一侧脸颊鼓起，拽刷把头顶拉出一个尖，最后用抹刷把嘴角揉顺。
::

## Sculpt 页和雕刻模式

::hero {lang}/sculpt_window.png frame
选中一个网格，运行 `Sculpt`：右边出现笔刷面板，命令行显示当前笔刷和它的选项。
::

::step {lang}/sculpt_tab.png frame
Sculpt 页上的按钮：

- ((1)) 进入雕刻模式；
- ((2)) 遮罩：清除、反转、按凹凸自动遮罩；
- ((3)) 局部加密；
- ((4)) 重建网格：体素重建、四边形重拓扑、手画拓扑、投影到目标；
- ((5)) 多边形组，以及把组的边界变成折痕。
mark 42,82,26 1
mark 170,82,26 2
mark 298,82,26 3
mark 470,82,26 4
mark 662,82,26 5
::

::step
雕刻模式里的操作：

- 在物体上按住拖动就是一笔；松开算一步撤销；
- [[Shift]] 拖动临时换成抹刷；[[Option]] 拖动反过来（堆变成压）；
- 方括号键 `[` 和 `]` 调笔刷半径，或在命令行改 `Radius=`、`Strength=`；
- 右键拖动照常转视图；
- [[Enter]] 或 [[Esc]] 退出雕刻模式。
::

## 先准备一个好雕的网格

::hero sculpt/ball.png
一个半径 40 的球，用体素重建成密度均匀的三角网格。这一章的图都用浅灰的 Balloon 显示：Pen 显示只画轮廓，雕出来的起伏在线稿上看不出来。
::

::step sculpt/ball.png
雕刻需要足够多、分布均匀的点。NURBS 球的控制点很少，先把它变成均匀的网格：

```
Sphere 0,0,0 40
VoxelRemesh Resolution=110 Output=Mesh DeleteInput=Yes Enter
```

`Resolution` 是最长边上的体素数，越大越细。`VoxelRemesh` 也能把几个重叠的物体合成一个网格，先拼大形、再一起雕就靠它。
::

::tip 动态拓扑
`Sculpt` 默认打开 `DynamicTopology`：笔刷下面的三角形太大时会自动切细，所以拉出尖角时不会出现被拉长的大三角。不想让网格变时用 `DynamicTopology=Off`；只想在一小块加密时用 `SculptSubdividePatch`。
::

## 几种常用笔刷

::grid4
sculpt/clay.png | 泥刷：沿表面堆上去，两笔是一条眉骨
sculpt/crease.png | 刻刷：一道窄槽，边缘收紧
sculpt/inflate.png | 鼓刷：每点沿自己的法线鼓起
sculpt/move.png | 拽刷：抓住头顶往上拉
::

::step sculpt/clay.png
选中网格，用泥刷，关掉对称：

```
Sculpt Brush=Clay Radius=9 Strength=70 Symmetry=Off
```

在球的正面横着拖两笔，就堆出一条眉骨。泥刷沿着这一片的平均方向往上堆，并把顶部压平一点，所以两笔叠起来是一条平顺的棱，而不是两个包。
::

::step sculpt/crease.png
换刻刷，在眉骨下面横着拖一笔：

```
Sculpt Brush=Crease Radius=5 Strength=70 Symmetry=Off
```

刻刷压下去的同时把两边往中间收，得到的是一道窄而清楚的槽。按住 [[Option]] 拖就是反过来，划出一条凸起的棱。
::

::step sculpt/inflate.png
鼓刷让每个点沿自己的法线往外走，适合脸颊、肌肉这样的饱满的形：

```
Sculpt Brush=Inflate Radius=12 Strength=60 Symmetry=Off
```
::

::step sculpt/move.png
拽刷不是一笔一笔地堆，而是抓住一块拖走。从头顶按下，往上拖：

```
Sculpt Brush=Move Radius=22 Strength=100 Symmetry=Off
```

半径决定被带动的范围；离笔刷中心越远动得越少，所以拉出来的尖是顺的。
::

::step sculpt/hero.png
最后用抹刷把嘴角揉顺（任何笔刷按住 [[Shift]] 也一样）：

```
Sculpt Brush=Smooth Radius=10 Strength=80 Symmetry=Off
```

其他笔刷：`Standard` 推、`Flatten` 压平、`Pinch` 往中心收、`SnakeHook` 拉出触角、`Twist` 绕法线转。
::

## 对称和遮罩

::step
**对称**：`Symmetry=X`（默认）时，在一边画一笔，另一边按 YZ 平面镜像同时画一笔；还有 `XY`、`XYZ`、`Off`。`SymmetryFrame=` 选按世界、工作平面还是物体自己的方向对称。本章的例子特意关掉了对称，好看清每一笔。
::

::step
**遮罩**：被遮住的地方笔刷不动，显示成暗色。

- `Brush=Mask` 用笔刷涂遮罩，按住 [[Option]] 擦掉；
- `MaskInvert` 反转遮罩，`MaskClear` 清掉；
- `MaskByCavity` 按凹凸自动遮：凹进去的地方被遮上，再用鼓刷或抹刷整体处理时，刻好的细节不会被抹平。
::

::tip 曲面和 SubD 也能雕
SubD 和 NURBS 曲面上，笔刷动的是控制点：雕完它还是一个光滑的 SubD 或曲面，可以接着用它们自己的命令。控制点太稀时先 `SculptSubdividePatch` 在那一块加密。多重曲面会先问要不要炸开；保持接缝时，接缝两边的控制点一起动，不会裂开。
::

## 雕完以后：四边形重拓扑

::pair
sculpt/hero.png | 雕好的三角网格
sculpt/quads.png | QuadRemesh 之后：约 600 个四边形的 SubD
::

::step sculpt/quads.png
雕刻用的三角网格很密，不好接着编辑。`QuadRemesh` 在它上面铺一层整齐的四边形：

```
QuadRemesh TargetQuadCount=600 Output=SubD Enter
```

`TargetQuadCount` 是大约要多少个四边形；`Output=SubD` 直接得到 SubD。原来的网格保留。四边形沿着形体的走向排列，雕出来的大形都在，细小的笔触会被光顺掉：细节越多，需要的四边形越多。
::

::tip 多边形组引导拓扑
`Polygroups By=Angle` 按折角把网格分成几组；`QuadRemesh KeepPolygroups=Yes` 让四边形的边沿着组的边界走；`GroupsToCreases` 把组的边界变成 SubD 的折痕。手画拓扑线用 `RetopoDraw`。
::

::ai 让 AI 来做
雕刻是拖动出来的，AI 通过 MCP 没有鼠标，所以雕刻本身更适合人来做。AI 能做的是前后两头：用 `VoxelRemesh` 合并、准备网格，用 `QuadRemesh`、`Polygroups` 整理结果，用 `check mesh_health` 检查网格是否干净。需要程序化的起伏时，AI 更适合用 SDF（第 20 章）或修改器（第 16 章）。
::

::recap 小结
- 先 `VoxelRemesh` 得到均匀的网格，再 `Sculpt`。
- 泥刷堆、刻刷划槽、鼓刷鼓起、拽刷拉、抹刷揉顺；[[Shift]] 临时抹，[[Option]] 反向。
- `Symmetry` 镜像下笔，遮罩保护不想动的地方。
- 雕完用 `QuadRemesh Output=SubD` 得到干净的四边形 SubD。
::

**练一练**：雕一块鹅卵石。`Ellipsoid` 画一个扁的椭球，`VoxelRemesh Resolution=96 Output=Mesh DeleteInput=Yes Enter`；用 `Flatten` 把底面压平，用大半径、低强度的 `Clay` 在顶面随意抹几笔，最后 `MaskByCavity` 遮住凹处，再整体抹一遍。
