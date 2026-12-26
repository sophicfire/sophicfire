---
book: Sophicfire 教程
chapter: 14
title: Sketch：草图画法和草图显示
kicker: 画一个面，推成体块；一条线切开一个面，拉起来就是屋顶
---

::lead
Sketch 是一套“面先行”的建模方式：在地上画一个矩形，它就是一个面；把面往上推，就成了体块；在体块的面上再画线，线把面切成两块，每一块都能单独推拉、移动、上色。它适合方案阶段的快速推敲：房子、家具、体量研究。Sketch 物体随时可以转成普通的多重曲面，接着用 NURBS 工具做细。
::

::learn 本章你会学到
- Sketch 页上的按钮分几组，Sketch 模式的单键快捷键
- 画面、推拉：从一个矩形到一个体块
- 线会切开面：移动一条边就能做出坡屋顶
- `SketchHole` 开洞、`SketchOffset` 偏移再推进去
- 给面上色，Sketch 显示模式
- 墙、窗、门、屋顶这几个建筑小工具
::

::hero sketch/hero.png
本章最后一节做出来的小房子：一圈 200 厚的墙，两扇窗、一扇门，双坡屋顶挑出 500。一共七条命令。
::

## Sketch 页和 Sketch 模式

::hero {lang}/sketch_window.png frame
打开 Sketch 模式、正在画矩形时的主窗口。视图换成了 Sketch 显示：浅色的背景，面是实色的，边是深色的线。
::

::step {lang}/sketch_tab.png frame
Sketch 页的按钮从左到右分成几组：

- ((1)) 画：线、矩形、圆、多边形、弧；
- ((2)) 改：推拉、移动、旋转、偏移、路径跟随、橡皮擦、切开、开洞；
- ((3)) 组织：成组、做成组件、炸开、进组编辑、上色；
- ((4)) 转换：转成多重曲面、从多重曲面转回来、转成 SubD；
- ((5)) 显示：Sketch 显示模式、轴测 / 透视切换、阴影、Sketch 模式开关；
- ((6)) 后面几个按钮各带一组弹出工具：放样点、沿路径拉伸、点和边的编辑、阵列、墙、楼梯、门窗、屋顶。
mark 103,50,22 1
mark 354,50,22 2
mark 605,50,22 3
mark 760,50,22 4
mark 896,50,22 5
mark 1128,50,22 6
::

::step
**Sketch 模式**：点状态栏上的 Sketch 开关（或者运行 `SketchMode`），单个字母就是一个工具，不用打字：

- [[L]] 线、[[R]] 矩形、[[C]] 圆、[[G]] 多边形、[[A]] 弧
- [[P]] 推拉、[[M]] 移动、[[Q]] 旋转、[[F]] 偏移
- [[E]] 橡皮擦、[[B]] 上色、[[K]] 切开、[[H]] 开洞
- [[Space]] 结束当前工具（回到选择），[[I]] 轴测和透视来回切

想在命令行上打字时先按 [[Tab]]，打完回车，单键又回来了。模式开着时当前视图换成 Sketch 显示，关掉就换回原来的显示。
::

## 第一个体块：画面，再推拉

::hero sketch/pull.png
8 × 6 m 的矩形，往上推 3 m。
::

::step sketch/rect.png
运行 `SketchRectangle`，点第一个角，再点对角（或者打 `8000,6000`）。命令行上的 `Pull=No` 表示画完就停，得到的是一个面：

```
SketchRectangle Pull=No 0,0,0 8000,6000
```
::

::step sketch/pull.png
运行 `SketchPushPull`，点这个面，打 `3000` 回车，面往上推出一个 3 m 高的体块。正数往外，负数往里；往里推到对面就推穿了。

直接回车用上一次的距离，所以一排面可以连着推同样的高度。
::

::tip 一步画完
`Pull=Yes` 时矩形画完接着问高度，一行就是一个体块：

```
SketchRectangle Pull=Yes 0,0,0 8000,6000 3000
```
`Pull` 会记住，下次运行还是这个值。
::

## 一条线切开面，移一条边做屋顶

::hero sketch/ridge.png
顶面中间画一条线，把这条线往上移 1.2 m，两块顶面就成了两坡屋顶，两头的山墙跟着长高。
::

::step sketch/line.png
画在 Sketch 面上的线会切开这个面。从顶面一边的中点画到另一边的中点：

```
SketchLine 0,3000,3000 8000,3000,3000 Enter
```

顶面成了两块，各自是一个面。
::

::step sketch/ridge.png
运行 `SketchMove`，点这条线（点的位置就是移动的起点，点在中点上），再打 `4000,3000,4200` 回车。

线升高了 1.2 m，连着它的面全部跟着倾斜：两块顶面成了屋面，两头的端面长成了五边形的山墙。Sketch 里移动点、边、面都是这样，相连的面一起变。
::

## 开洞，偏移，推进去

::hero sketch/offset.png
正面一扇门洞、两个窗洞，东边的山墙先偏移一圈再推进去 300，成了一个凹进去的框。
::

::step sketch/door.png
`SketchHole` 在一个面上开矩形的洞：点第一个角，点对角，给深度。门洞从地面开始：

- 第一个角点在正面底边上（`3200,0,0`）；
- 对角点在 `4800,0,2400`；
- 深度打 `900`，开出一个 900 深的门廊。

深度超过对面时直接切穿，打 `Through` 也是切穿。
::

::step sketch/windows.png
同样的办法开两个窗洞，各 1500 × 1300，深 250。

一个面上开了洞以后，洞口四周还是同一个面，洞底是新的面，都能接着推拉。
::

::step sketch/offset.png
`SketchOffset`：点东边的山墙，打 `600`，面的轮廓往里偏移 600，面分成外圈和里面一块。再用 `SketchPushPull` 点里面那块，打 `-300`：推进去 300，留下一圈框。
::

::tip 切开、跟随、擦掉
- `SketchCut` 沿一个面把体块整个切成两块，另一半成为单独的 Sketch 物体。
- `SketchFollowMe` 让一个面（轮廓）沿一条边或一圈边扫过去，做檐口、踢脚线。
- `SketchEraser` 擦掉一条边，两边的面合成一个；按住 [[Shift]] 是隐藏边，按住 [[Ctrl]] 是柔化边（Mac 和 Windows 都是这个键）。
::

## 上色和 Sketch 显示

::pair
sketch/house_pen.png | Pen 显示：只看线
sketch/house_sketch.png | Sketch 显示：面带颜色，背景是浅色的
::

::step
`SketchPaint` 给一个面上色，`Color=` 选色块：`Brick`、`Ochre`、`GreyBlue`、`Sand`、`Stone`……一次点一个面：

```
SketchPaint Color=Brick
```

按住 Option（Alt）点一个面是吸取它的颜色；按住 Shift 点，是把连着的同色的面一起换色。上过色的面推拉、切开以后颜色还在。

Sketch 页上的 Sketch 显示按钮把当前视图换成 Sketch 显示；旁边的轴测按钮（Sketch 模式里是 [[I]]）在轴测和透视之间切换，相机位置不变。
::

## 建筑小工具：墙、窗、门、屋顶

::hero sketch/openings.png
一条闭合的线生成一圈墙；在墙上点一下，就是一扇窗或一扇门。屋顶是本节最后一步。
::

::step sketch/walls.png
先画房子的外轮廓，选中它，再生成墙。`Align=Left` 表示墙长在线的左手边（沿着线走，逆时针画的轮廓左手边就是里面）：

```
Polyline 0,0,0 8000,0,0 8000,6000,0 0,6000,0 0,0,0
SketchWall Align=Left Thickness=200 Height=3000 Enter
```
::

::step sketch/openings.png
`SketchWindow` 在墙上点一下，开出窗洞并装上窗框；`Left=` 是到墙面左端的距离，`Sill=` 是窗台高度：

```
SketchWindow Width=1500 Height=1400 Sill=900 Left=1000
SketchDoor Width=1000 Height=2200 Left=3500
```

每条命令之后在南墙外面点一下，回车。窗和门挂在墙上：墙推拉、移动时它们跟着走。
::

::step sketch/hero.png
屋顶要一圈水平的线或一个水平的面。在墙顶的高度画一圈线，选中它：

```
Polyline 0,0,3000 8000,0,3000 8000,6000,3000 0,6000,3000 0,0,3000
SketchRoof Type=Gable Pitch=40 Overhang=500 Enter
```

`Type=` 还有 `Hip`（四坡）、`Shed`（单坡）、`HipAndGable`（歇山）、`Mansard` 等。弹出工具里还有楼梯（`SketchStair`）、椽子、窗格、百叶。
::

::tip 转成普通实体
Sketch 物体靠“面会被线切开、相连的面一起动”工作。要倒圆角、做布尔运算时，选中它运行 `SketchToPolysurface`，它就成了普通的多重曲面；`SketchFromPolysurface` 把平面组成的多重曲面再变回 Sketch 物体。一组不想和旁边粘在一起的东西，先 `SketchMakeGroup`。
::

::ai 让 AI 来做
AI 客户端用 `run_command` 跑这些命令；要点一个面或一条边的地方，用 `send_input click=[x,y,z]` 给出面上或边上的一个点，就像本章每一步给的坐标那样。`describe_command SketchWindow` 给出每个选项和一条能直接跑的例子。做完后 `SketchToPolysurface` 转成多重曲面，就能用 `list_faces` 按名字找面、用 `push_face` 推拉。
::

::recap 小结
- 先画面，再 `SketchPushPull` 推成体块；`SketchRectangle Pull=Yes` 一步做完。
- 画在面上的线会把面切开；移动点、边、面时相连的面一起变。
- `SketchHole` 开洞，`SketchOffset` 偏移后再推，`SketchPaint` 上色。
- 墙、窗、门、屋顶各一条命令，窗和门跟着墙走。
- 要用 NURBS 工具时 `SketchToPolysurface`。
::

**练一练**：做一个 6 × 4 m 的小屋。照前三节的做法，只换数字：

```
SketchRectangle Pull=Yes 0,0,0 6000,4000 2500
SketchLine 0,2000,2500 6000,2000,2500 Enter
```

再用 `SketchMove` 点这条线，打 `3000,2000,4000` 把它升高 1500；最后用 `SketchHole` 在正面开一个 1000 × 2100 的门洞，深 `600`。试试把屋脊线升得更高，看两头的山墙怎么跟着变。
