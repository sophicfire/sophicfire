---
book: Sophicfire 教程
chapter: 7
title: SubD 细分
kicker: 一个粗的面笼子，显示成光顺的曲面：拉面、折边、镜像一半，再转成 NURBS
---

::lead
SubD 是另一种塑形方式。你改的是一个只有几块面的粗笼子，Sophicfire 画出笼子拉出来的那张光顺曲面。拉出一块面，曲面就顺顺地跟着鼓出来；没有一张张要拼的曲面，也没有要倒圆角的接缝。形对了，`ToNURBS` 把它变成普通的多重曲面，交给实体工具。
::

::learn 本章你会学到
- SubD 基本体：`SubDBox`、`SubDSphere`、`SubDCylinder`
- 选 SubD 的面、边和点
- `ExtrudeSubD` 拉出面，`Crease` 让边保持锐利
- 方块模式和光顺模式：`SubDDisplayToggle`
- 用 `Reflect` 做对称，用 `ToNURBS` 转换
::

::hero sf07/step_4.png
本章的形：一个 SubD 盒子，中间往上拉了两次，底边折硬，四步做出一个旋钮。
::

::fig {lang}/sf07/diagram_subd.svg
你改的是笼子（黑虚线），得到的是光顺的曲面。拉一块面（红色），它周围的曲面跟着动。
::

## SubD 基本体

::step sf07/primitives.png
一个 SubD 盒子、一个球和一个圆柱：
::

```
SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 30,30,0 30
SubDSphere Type=QuadSphere 60,15,15 15
SubDCylinder Caps=Yes 100,15,0 15 30
```

它们的问法和对应的 NURBS 基本体一样（角点和高度，中心和半径）。`XFaces`、`YFaces`、`ZFaces` 设盒子每个方向有几块面：面越多，能拉的地方越多，笼子也越重。形需要几块就从几块开始。

## 拉一块面，折一条边

手工选 SubD 的部分：点一下状态栏左端的“点”“边”“面”（或按 [[1]]、[[2]]、[[3]]），之后点选、框选到的就是这种部分；按 [[0]] 回到选整个物体。不切换也行：按住 [[Cmd]]+[[Shift]] 点击，光标下的面、边或点就被选中，[[Cmd]]+[[Shift]]+拖框选中框里的部分。本章用打字给一个区域来选，这样每一步都能准确重复。

::step sf07/step_1.png
一个 SubD 盒子，顶面每边三块面：
::

```
SubDBox XFaces=3 YFaces=3 ZFaces=2 0,0,0 60,60,0 30
```

::step sf07/step_2.png
选中顶面中间那一块，往上拉 20：
::

```
SelSubDRegion Kind=Faces Box=19,19,29,41,41,31
ExtrudeSubD 20
```

`SelSubDRegion` 选中心落在两个角点之间那个盒子里的面（这里是围着顶面中间的一个薄盒子）。`ExtrudeSubD` 沿法线推出选中的面，并在侧面补上新的面。

::step sf07/step_3.png
选中新的顶面，再拉一次，这次 12：
::

```
SelSubDRegion Kind=Faces Box=19,19,49,41,41,51
ExtrudeSubD 12
```

::step sf07/step_4.png
选中底面的边（从 `-1,-1,-1` 到 `61,61,1` 的盒子把它们全框住），折硬：
::

```
SelSubDRegion Kind=Edges Box=-1,-1,-1,61,61,1
Crease
```

折过的边保持锐利，周围的一切照样光顺。`RemoveCrease` 让它重新变顺。

::step sf07/boxmode.png
`SubDDisplayToggle`（或者在命令行空着时按 [[Tab]]）让选中的 SubD 在光顺模式和方块模式之间切换。方块模式里看到的就是笼子本身，选面选边往往更方便。
::

## 切线、内收、切角

::pair
sf07/inset.png | `Inset`：顶面的四块面往里收，多出一圈面
sf07/bevel_vertex.png | `BevelVertex`：一个角点切掉，换成一小块面
::

```
SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 60,60,0 40
SelSubDRegion Kind=Faces Box=-1,-1,39,61,61,41
Inset 10
```

```
SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 60,60,0 40
SelSubDRegion Kind=Vertices Box=59,-1,39,61,1,41
BevelVertex Segments=1 14
```

这几个工具用手做最直观，不输数字时宽度跟着鼠标走，点一下确定：

- `Inset`（选中 SubD 的面后按 [[I]]）：鼠标往里移，圈就变宽。收完里面的面还选着，接着按 [[E]] 挤出，就是凹槽或凸台。
- `Bevel` 和 `BevelVertex`：鼠标离选中的边或点越远，切得越宽。`BevelVertex` 只切点，网格的点也能切。
- `Knife`（按 [[K]]）：在节点或结构线上一个点一个点地点过去，回车切开，就多出一条结构线。光顺模式和方块模式都能切；想把点落在一块面的中间，按住 [[Option]]。笼子很粗时，切一刀曲面会明显变一点，预览里先看得到。

## 对称

::pair
sf07/reflect_1.png | 一个 SubD 盒子，从一侧拉出一条胳膊
sf07/reflect_2.png | `Reflect X`：一侧沿 YZ 平面镜像过去
::

```
SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 30,40,0 30
SelSubDRegion Kind=Faces Box=29,19,14,31,41,31
ExtrudeSubD 25
SelAll
Reflect X
```

`Reflect` 留下大的一侧，删掉另一侧，再把留下的沿平面镜像过去。两半保持联动：之后改一侧，另一侧跟着变。`RemoveSymmetry` 解除联动。

## 从 SubD 到 NURBS

::step sf07/tonurbs.png
`ToNURBS` 把 SubD 变成 NURBS 多重曲面。原来的 SubD 封闭，结果也封闭，第 6 章的实体工具都能用在它上面：

```
ToNURBS Merge=Yes DeleteInput=Yes
```

`Merge=Yes` 把结果合并成尽量少的面。`ToSubD` 反过来，把网格或多重曲面变成 SubD。
::

::fig {lang}/sf07/tab.png frame
((1)) 细分工具页：((2)) `SubDSphere`；((3)) `SubDBox`；((4)) `Reflect` 镜射细分物件；((5)) `ExtrudeSubD`；((6)) `ToNURBS` 转换为 NURBS；((7)) `SubDDisplayToggle` 切换细分显示。侧栏的“细分”页里也是这些工具。
mark 752,34,17 1
mark 140,55,15 2
mark 214,55,15 3
mark 709,55,15 4
mark 783,55,15 5
mark 882,55,15 6
mark 931,55,15 7
::

::tip 面少，面匀
笼子粗、面都是四边形而且大小差不多时，SubD 最好塑形。只在形需要细节的地方加面（`InsertEdgeloop` 在你选的边旁边加一圈边）。一个满是小面的笼子改起来慢，还容易起伏不平。
::

::ai 交给 AI
AI 客户端像本章这样用 `SelSubDRegion` 选 SubD 的部分，或者用 `select_parts` 按编号选，然后运行 `ExtrudeSubD`、`Crease` 等等。`get_object` 报告笼子的面数和 SubD 是否封闭；方块模式下的 `screenshot` 让它看见正在改的笼子。
::

::recap 小结
- `SubDBox`、`SubDSphere`、`SubDCylinder` 起一个形；`XFaces` 之类的选项设笼子。
- [[Cmd]]+[[Shift]]+点击选面、边、点；`SelSubDRegion` 按打进去的盒子选。
- `ExtrudeSubD` 拉面，`Crease` 折硬边，`Reflect` 镜像一半。
- `SubDDisplayToggle` 显示笼子，`ToNURBS` 做成多重曲面。
::

**练一练**：用 `XFaces=3 YFaces=1 ZFaces=1` 做一个 90 × 30 × 20 的 `SubDBox`。用 `ExtrudeSubD` 把两头的端面各拉出 15，把底面的边折硬，再转成 NURBS。一块平底的香皂就做好了。
