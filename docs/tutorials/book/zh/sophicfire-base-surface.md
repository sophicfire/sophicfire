---
book: Sophicfire 教程
chapter: 17
title: 底面先行：截面笼子、大形手柄、贴合
kicker: 先有一张干净的底面，细节贴在上面；底面改了，细节跟着走
---

::lead
做一张大的连续曲面（一个曲面屋顶、一件产品的外壳、一块雕塑）时，最容易犯的错是一开始就把开口、凹槽、分缝都做进同一张面里，结果面越来越密，形越改越乱。这一章讲另一种顺序：先用几个截面搭一个点很少的笼子，当底面；用手柄整体地调它的大形；大形对了，再把细节画在旁边、贴到底面上。细节是一层修改器，底面再改，它们自动跟着。
::

::learn 本章你会学到
- `SectionCage`：用一张截面表生成一个干净的 SubD 笼子
- `FormHandle`：按截面、按整体调大形（放大一段、弯、锥、扭）
- `ConformTo`：把细节贴到底面上，底面改了细节跟着变
- `FitBase`：让整个笼子贴近一个参考形体
::

::hero base/hero.png
一个长 2 m 的卵石形外壳：五个截面生成的笼子，中段用手柄放大了一圈；上面三个圆环和两条接缝线是后来贴上去的细节。
::

## 四个工具和做事的顺序

::fig {lang}/diagram_base_steps.svg
先定几个截面，再连成一个笼子；手柄一次推动一整段；细节最后贴上去，跟着底面走。红色是这一步做的事，虚线是上一步的样子。
::

::step {lang}/base_tab.png frame
这四个工具在 Live 页上，挨在一起：

- ((1)) `ConformTo` 贴合到导向物体；
- ((2)) `FormHandle` 大形手柄；
- ((3)) `FitBase` 整体贴合到参考；
- ((4)) `SectionCage` 截面笼子。

按做事的顺序是从右往左：先 ((4))，再 ((2))，然后 ((1))，需要对参考时用 ((3))。
mark 514,82,26 1
mark 578,82,26 2
mark 642,82,26 3
mark 706,82,26 4
::

## 截面笼子

::hero base/cage.png
五个截面，一个折痕环，生成一个 SubD 笼子。只建了一半，另一半是镜像出来的。
::

::step base/cage.png
`SectionCage` 读一张截面表：沿 `Axis=X` 方向放几个站位，每个站位一个半截面，从顶部中线绕到底部中线。表的写法：

- 站位之间用 `/` 隔开，每个站位以“位置:”开头；
- 截面上的点用 `;` 隔开，每个点是“横向,高度”。

本例五个站位，在 0、300、900、1500、2000，每个截面五个点。两头的截面小，中间的大，形就有了：

```
SectionCage Axis=X Crease=shoulder@p1:soft Table=0:0,260;180,240;260,120;180,10;0,0/300:0,400;330,370;440,180;330,15;0,0/900:0,460;420,430;520,200;390,15;0,0/1500:0,430;390,400;480,190;360,15;0,0/2000:0,260;200,240;280,120;190,10;0,0
```
::

::step
`Crease=shoulder@p1:soft` 在每个截面的第 2 个点（`p1`，从 0 数）那一列做一条软折痕，名字叫 `shoulder`：外壳顶面和侧面之间那条线。名字会留在物体上，后面的手柄可以直接用。

为什么点要少：一张大面的控制点越少，曲面越顺；五个站位、五个点就是一个 5 × 5 的笼子。点多了，每个点都要单独照顾，面就容易起伏。
::

::tip 回答里有什么
命令行回答会列出面数、奇异点、开放边和带名字的环线，并建议下一步。`check base_surface`（AI 工具 `check`）给笼子打分：开口、奇异点的位置、环线是否顺、两半是否对称。
::

## 大形手柄

::grid4
base/cage.png | 原来的笼子
base/handle_section.png | 中段放大：At=1000 Scale=1.25,1.35
base/handle_bow.png | 整体拱起：Bow=0,0,220
base/handle_twist.png | 锥化加扭转：Taper=0.6 Twist=30
::

::step base/handle_section.png
`FormHandle` 一次动一整段，而不是一个点一个点地拉。选中笼子：

```
FormHandle At=1000 Falloff=700 Scale=1.25,1.35
```

`At=` 是沿长度方向的位置，`Falloff=` 是向两边逐渐减弱的长度，`Scale=宽,高` 是这个位置的截面放大多少。离 `At` 越远影响越小，所以过渡是顺的。
::

::step base/handle_bow.png
整体的手柄作用在整个笼子上：

```
FormHandle Bow=0,0,220
```

`Bow=` 让两头不动、中间拱起（这里向上 220）。还有 `Taper=`（一头到另一头逐渐收小）、`Twist=`（一头到另一头转多少度）、`Lean=`（整体倾斜）。
::

::step base/handle_twist.png
几个手柄可以写在同一行：

```
FormHandle Taper=0.6 Twist=30
```

`Save=名字` 把选中的点存成一组，以后用 `Name=名字 Move=x,y,z` 整组移动；`SectionCage` 的折痕名也能这样用。
::

## 细节贴到底面上

::pair
base/details_flat.png | 三个圆和两条线，画在外壳上方的平面上
base/details_on.png | ConformTo 之后：沿 Z 投下来，贴在外壳上，离开 8
::

::step base/details_on.png
细节不切进底面，而是画在旁边，再贴上去。选中三个圆和两条线（导向是笼子，这里笼子是 1 号）：

```
ConformTo Guide=#1 Method=Direction Direction=0,0,-1 Height=Snap Offset=8
```

- `Method=Direction` 沿给定方向投（这里从上往下）；`Nearest` 投到最近的点。
- `Height=Snap` 落到底面上，再沿法线离开 `Offset`；`Keep` 保持原来的距离，只跟着底面变形。

贴合是细节上的一层 `Conform` 修改器，可以用 `EditModifiers` 改数字。
::

::step base/hero.png
现在回去改底面：选中笼子，把中段放大。细节没有被重新随便投一次，而是跟着它原来贴着的那一块走：

```
FormHandle At=1000 Falloff=700 Scale=1.25,1.35
```
::

::step base/details_follow.png
再让整体拱起来，细节又一次跟上：

```
FormHandle Bow=0,0,220
```

底面和细节分开，底面一直干净；改大形不用重做细节。
::

## 整体贴合到参考

::pair
base/fit_before.png | 笼子和一个参考形体（一个椭球），大小、比例都不一样
base/fit_after.png | FitBase 之后：笼子整体贴近参考，参考已隐藏
::

::step base/fit_after.png
有参考形体（扫描网格、别人给的体块、一个椭球）时，`FitBase` 让整个笼子一起贴过去：

```
FitBase Target=2 KeepMirror=Yes
```

它不是逐点吸附：每一轮先量笼子的极限曲面离参考多远，再把这些偏差在笼子上光顺开，整体移动。`Stiffness` 越大越整体，`Fair` 加一点光顺，`KeepMirror=Yes` 让中线上的点留在镜像面上，`KeepCreases=Yes` 保住折痕和开放边。回答给出贴合前后的平均偏差。
::

::tip 什么时候该停
`FitBase` 会让笼子更接近参考，但参考本身是粗的（低模、扫描噪声）时，笼子也会跟着起伏。每次贴合后看一看截面线顺不顺；变差了就撤销，少贴一点（`Iterations` 少一些，`Stiffness` 大一些）。
::

::ai 让 AI 来做
这套顺序本来就是给 AI 准备的：AI 先读参考的大关系，写出一张截面表跑 `SectionCage`，用 `check base_surface` 看分数，用 `FormHandle` 调大形（一次一个数字，比移动几十个点可靠），最后 `ConformTo` 贴细节。`get_guide topic=base_surface` 给出完整的方法；`describe_command SectionCage` 给出表的写法。
::

::recap 小结
- 先做底面：`SectionCage` 用几个截面生成一个点很少的笼子。
- `FormHandle` 一次推动一整段：`At` `Scale` 改一段截面，`Bow` `Taper` `Twist` `Lean` 改整体。
- 细节画在旁边，`ConformTo` 贴上去；底面再改，细节跟着走。
- 有参考时 `FitBase` 整体贴合，变差就撤。
::

**练一练**：用同一张截面表生成笼子，先 `FormHandle Taper=0.7`，让一头变小；再画一条沿长度方向的曲线，放在外壳上方，用 `ConformTo` 贴上去，`Offset=0`。最后 `FormHandle At=1500 Falloff=500 Scale=1.4,1.2`，看这条线怎么跟着鼓起来。
