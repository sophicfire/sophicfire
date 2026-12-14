---
book: Sophicfire 教程
chapter: 23
title: 积木：把形体搭成能拼的砖
kicker: 标准尺寸、一层压一层错缝，知道要几块，按层一步步搭
---

::lead
`Bricks` 把一个形体变成一个真的能搭出来的积木模型：每块都是标准尺寸的砖或薄板，上面有凸点，一层压一层错开接缝，搭起来不会散。它还会告诉你一共要多少块、什么尺寸、什么颜色，哪里只靠一处连着不牢，并能一层一层地放给你看，照着搭。
::

::learn 本章你会学到
- `Bricks`：把网格、SubD、曲面、多重曲面搭成砖或薄板
- 尺寸和颜色：`Units`、`Studs`、`Palette`
- `BricksParts`：零件清单
- `BricksSteps`：按层看搭建步骤
::

::hero bricks/hero.png
一座小房子：一个长方体加一个三角形的屋顶，用标准尺寸的砖搭出来。
::

## Bricks 页

::step {lang}/bricks_tab.png frame
Bricks 页上只有三个按钮：

- ((1)) 搭成积木；
- ((2)) 零件清单；
- ((3)) 搭建步骤。
mark 42,82,26 1
mark 106,82,26 2
mark 170,82,26 3
::

## 从形体到积木

::pair
bricks/shape.png | 原来的形体：一个长方体和一个三棱柱合成的小房子
bricks/bricks.png | Bricks 之后：标准尺寸的砖，屋顶是一级级退进去的台阶
::

::step bricks/shape.png
先做一个形体。房子 96 × 64 × 40，屋顶是一个三棱柱，两者并在一起：

```
Box -48,-32,0 48,32,0 40
Polyline -56,-36,40 -56,36,40 -56,0,72 -56,-36,40 Enter
ExtrudeCrv Solid=Yes 112
BooleanUnion
```

（`ExtrudeCrv` 前选中三角形；`BooleanUnion` 前选中长方体和三棱柱。）
::

::step bricks/bricks.png
选中房子，运行：

```
Bricks Mode=Bricks Units=Real Enter
```

行尾的 `Enter` 就是生成。不写它时，视图里先显示排好的砖，命令行说一共多少块、几层、是不是一整块、有几处弱点；改选项会重新排，满意了再回车。

- `Units=Real` 用标准尺寸：凸点间距 8 mm，砖高 9.6 mm（按文件单位换算）；写一个数就是自己定凸点间距，其他尺寸按比例；
- `Studs=` 写一个数，把形体缩放成横向这么多个凸点；`Model` 保持原来的大小；
- 只靠一处连着的地方标成品红色的点，悬空的部分标成橙色的点。

生成的砖放在 “Bricks::Layer 01”、“Bricks::Layer 02”…… 图层上，整个模型是一个组。
::

::tip 砖块怎么排
排法先用一遍贪心算法：每层尽量用大的砖，接缝和下面一层错开；然后随机地改进 `Iterations` 次（默认 1000），找块数更少、更牢的排法。用的砖有 1×1 到 2×8 十几种，两个方向都能放。
::

## 薄板和颜色

::pair
bricks/bricks.png | Mode=Bricks：一层 9.6 mm
bricks/plates.png | Mode=Plates：一层 3.2 mm，坡面台阶更细
::

::step bricks/plates.png
`Mode=Plates` 用薄板：每层只有砖的三分之一高，同样的形体分成更多层，斜的屋顶更顺：

```
Bricks Mode=Plates Units=Real Enter
```

颜色取形体的显示颜色，归到最接近的积木颜色上。`Palette=Standard` 只用内置的 22 种常见颜色，`Own` 只用自己加的颜色（`AddColor=#rrggbb:名字`），`All` 两者都用。
::

## 零件清单和搭建步骤

::hero bricks/steps.png
BricksSteps：当前这一层正常显示，下面的层变淡，上面的层先藏起来。
::

::step bricks/steps.png
`BricksSteps` 一层层地放给你看：

```
BricksSteps Ghost=Yes
```

第 1 步只显示最下面一层；每按一次回车（或 `Next`）往上一层。`Previous`、`First`、`Last`、`Step=5` 跳到别的步。最后一步再按回车或 [[Esc]] 退出，全部恢复显示。
::

::step
`BricksParts` 打开零件清单窗口：每种零件一行，数量、尺寸、砖还是板、颜色和色值，最后一行是合计。拿着这张单子就能去配零件。
::

::ai 让 AI 来做
`Bricks` 是选中再运行的命令，AI 可以直接用，回答里的块数、层数和弱点个数就是检查结果。想让模型更牢时，AI 可以调大 `Iterations`，或把形体上太细的部分加粗再搭。也有同名的节点 `Bricks`，能放进节点图里，形体变了积木跟着重算。
::

::recap 小结
- `Bricks` 把形体搭成标准尺寸的砖（`Mode=Bricks`）或薄板（`Mode=Plates`），接缝错开。
- `Units` 定尺寸，`Studs` 定大小，`Palette` 定颜色。
- `BricksParts` 列零件，`BricksSteps` 一层层地看搭法。
::

**练一练**：画一个半径 40 的球，用 `Bricks Mode=Plates Studs=12 Enter` 把它搭成横向 12 个凸点的积木球，再用 `BricksSteps` 看看一共几层，最宽的是第几层。
