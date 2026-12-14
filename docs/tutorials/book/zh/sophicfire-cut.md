---
book: Sophicfire 教程
chapter: 15
title: Cut：在面上画刀
kicker: 画一个形状，切、加、分块、内缩、划线——而且切完还能改
---

::lead
硬表面造型里最常做的一件事，是在一个面上画个形状，拿它往里切或者往外加。Cut 页把这件事收成一条命令 `DrawCut`：点一个面，画轮廓，给深度，回车。切出来的口子是“活的”：那把刀一直留着，移动它、改它的尺寸，切口跟着变，到满意了再定下来。
::

::learn 本章你会学到
- Cut 页的四个按钮各做什么
- 用 `DrawCut` 切出第一刀，以及一行命令写完的写法
- 七种模式：切、加、交、分块、内缩、划线、只生成
- 刀是活的：`EditCutters` 改刀、直接移动刀
- `ApplyCutters` 把切口定下来，`ExtractCutter` 把刀拿出来再用
::

::hero cut/hero.png
本章结束时你能做出的块：顶面一排通风槽和一个通孔，正面压进一块板，侧面加出一个凸台。每一刀都是一条 `DrawCut`。
::

## Cut 页在哪

::hero {lang}/cut_window.png frame
运行 `DrawCut` 时的主窗口：((1)) Cut 页（中文界面里叫“切削”）；((2)) 它的四个按钮；((3)) 右侧的 DrawCut 面板；((4)) 命令行上同样的选项，可以点，也可以打。
mark 695,11,22 1
mark 53,32,46 2
mark 1166,220,110 3
mark 640,692,48 4
::

::step {lang}/cut_tab.png frame
Cut 页在“草图”页后面，一共四个按钮，实体菜单里也有同样的四项：

- `DrawCut` 绘制切削：在面上画刀，切、加、分块……
- `EditCutters` 编辑切削体：改选中的刀，切口跟着变
- `ApplyCutters` 应用切削体：把活的切口定下来
- `ExtractCutter` 提取切削体：把一刀的刀拿出来再用
::

## 第一刀：在顶面开一个槽

::hero cut/pocket.png
一个 120 × 80 × 50 的块，顶面中间开出一个 50 × 24、深 12、四角倒圆的槽。槽口红色的线框就是那把刀。
::

::fig {lang}/diagram_cut_steps.svg
一刀分四步：选面、画轮廓、给深度、切掉。红色是这一步在做的事，红虚线是被拿走的部分。
::

::step cut/box.png
先做一个块：

```
Box 0,0,0 120,80,0 50
```
::

::step {lang}/drawcut_panel.png frame natural=0.42
选中块，点 Cut 页的第一个按钮（或输入 `DrawCut`）。右侧出现 DrawCut 面板：((1)) 现在要做什么；((2)) 模式，默认是“切”；((3)) 刀的形状，默认是矩形。

点一下块的顶面，这一下就是矩形的第一个角；再点对角，轮廓就画好了。
mark 270,85,44 1
mark 80,385,40 2
mark 80,685,40 3
::

::step cut/pocket.png
接着给深度：打 `12` 回车。直接回车表示切穿。

刀停在那里给你看结果，切口附近的新边标成红色。这时还能在面板上换模式、换形状；满意了按 [[Return]] 确定。
::

::tip 一行写完
画的每一步都能写成选项，一行就切完，不用点：

```
DrawCut Face=top Center=0,0 Size=50,24 Depth=12 Corner=Round,4
```
`Face=` 用面的名字（`top`、`side.south`、`side.east`……），`Center=` 是在这个面上的位置，`0,0` 是面的中间。
::

::pair
cut/pocket.png | `Depth=12`：一个 12 深的槽
cut/through.png | `Depth=Through`：同样的轮廓，切穿整个块
::

## 七种模式

::hero {lang}/diagram_cut_modes.svg
同一个块、同一把刀，七种用法。
::

模式在画的时候随时可以换（面板上的“模式”一排，或者命令行上的 `Mode=`）。下面八张图是同一把 44 × 30 的刀放在同一个块的顶面上，只换了模式：

::grid4
cut/box.png | 原来的块
cut/mode_cut.png | `Cut` 切：块减去刀
cut/mode_join.png | `Join` 加：块加上刀
cut/mode_intersect.png | `Intersect` 交：只留两者重叠的部分
cut/mode_slice.png | `Slice` 分块：切下的一块成为单独的物体（这里把它抬高了一点）
cut/mode_inset.png | `Inset` 内缩：压进去一块板，四周留一圈缝
cut/mode_knife.png | `Knife` 划线：只在面上划出线，体积不变
cut/mode_make.png | `Make` 只生成：只做出刀本身（抬高了一点），块不动
::

::step
**什么时候用哪种**

- 开槽、打孔、通风口：`Cut`。
- 凸台、加强筋、按钮座：`Join`。刀会自动往块里多伸一点点，贴着面加也能并成一个实体。
- 要单独上色、单独移动的一块面板：`Slice`。
- 面板下沉、盖板：`Inset`，用 `Thickness=` 定压进去多少。
- 只要分缝线，留给后面倒角或分色：`Knife`。
- 先做出刀，后面再用：`Make`。
::

::tip 还有两种
面板上“模式”一排还有 `Loop`（沿一圈切出环槽）和 `Gap`（一条线把物体分成两块、中间留缝）。以后的章节再讲。
::

## 刀是活的

::hero cut/live_3.png
六条圆头通风槽。槽的数量、形状、位置都是切完以后改出来的。
::

::step cut/live_1.png
先切三条槽：一把 8 × 44 的刀，用 `Array=` 排成三条，间距 16：

```
DrawCut Face=top Center=-16,0 Size=8,44 Depth=10 Array=3,16,X
```

刀放在 `Cutters` 图层上，块的修改器堆栈里多了一层 `Boolean`：切口是按这把刀算出来的，不是一次算死的。
::

::step cut/live_2.png
选中刀（点槽口的红线），运行 `EditCutters`，改成六条、两头倒圆、更深：

```
EditCutters Array=6,14,X Corner=Round,4 Depth=16 Move=-19,0
```

刀按新的设定重做，块上的槽跟着重算。
::

::step cut/live_3.png
刀本身也可以直接动：`Move`、旋转、操作轴都行。这里把刀往前挪了 12，槽跟着刀走。

撤销、重做、存盘再打开，刀和切口的关系都在。
::

::tip 暂时关掉一刀
`EditCutters Cut=Off` 让这一刀暂时不起作用（块像没切过，刀还留着），`Cut=On` 恢复。DrawCut 面板下方的“切削体”列表也能做同样的事。
::

## 定下来，再拿出来用

::hero cut/applied.png
`ApplyCutters` 以后：槽成了块本身的一部分，刀删掉了，画面上没有红线了。
::

::step cut/applied.png
选中块，运行：

```
ApplyCutters DeleteCutters=Yes
```

活的切口“烤”进块里，块不再跟着刀变。不写 `DeleteCutters=Yes` 时刀留在 `Cutters` 图层上，以后还能用。
::

::step cut/extract.png
一把刀用得好，可以拿出来用在别处。顶面切一个六边形，选中块，运行 `ExtractCutter`，拿出这一刀的刀；再用它在侧面切一刀：

```
DrawCut Shape=Polygon Sides=6 Face=top Center=-25,0 Radius=14 Depth=10
ExtractCutter
DrawCut Shape=Custom Curve=#刀的编号 Face=side.east Center=0,0 Depth=10
```

`Shape=Custom` 用的是拿出来那把刀的轮廓，侧面上切出来的和顶面一模一样。
::

::ai 让 AI 来做
AI 客户端用 `run_command` 跑同样的命令行。先用 `list_faces` 看面的名字，再一行一刀；`modifiers op=cutters` 列出所有的刀和它们切在哪里。DrawCut 的回话里会写清楚：切在哪个面、体积变了多少、新出来的面叫什么（例如 `cut1.floor`、`cut1.wall.n`）、刀的编号。
::

::recap 小结
- Cut 页四个按钮：`DrawCut` 画刀、`EditCutters` 改刀、`ApplyCutters` 定下来、`ExtractCutter` 拿出来。
- 一刀 = 选面 → 画轮廓 → 深度（回车切穿）→ 回车。每一步都能写成 `Name=Value` 选项，一行写完。
- 七种模式：`Cut` `Join` `Intersect` `Slice` `Inset` `Knife` `Make`。
- 刀是活的：移动它、`EditCutters` 改它，切口跟着变；`ApplyCutters` 以后才固定。
::

**练一练**：照着本章开头那张图做一个块。五行就够：

```
Box 0,0,0 120,80,0 50
DrawCut Face=top Center=-36,0 Size=7,44 Depth=12 Corner=Round,3.5 Array=5,11,X
DrawCut Shape=Circle Face=top Center=34,0 Radius=14 Depth=Through
DrawCut Mode=Inset Face=side.south Center=0,0 Size=96,26 Corner=Round,4 Depth=3 Thickness=2
DrawCut Mode=Join Face=side.east Center=0,0 Size=44,22 Corner=Round,6 Depth=6
```

每一条 `DrawCut` 之前先选中块（只选块，不要连刀一起选）。做完以后试着把通风槽改成七条。
