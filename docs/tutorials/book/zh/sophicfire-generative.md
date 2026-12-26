---
book: Sophicfire 教程
chapter: 22
title: 生成：生长的线、波浪带、折板壳、等距划分、膜结构、平板化
kicker: 给一个起点和几条规则，让形自己长出来
---

::lead
有些形不是画出来的，而是“长”出来的：一条线不停地变长，又和自己互相推开，长成珊瑚、脑纹一样的弯曲图案；一条线升起来成为一道起伏的墙；平面上几条中心线变成折来折去的带子，往上一推拱成一个折板壳。一张曲面上点几个起点，就能沿表面等距地划成条纹；一张粗网格抓住几个锚点，就绷成一张膜；一张双曲的屋面，用几种平板就能铺满。Generative 页的命令都是这样：你给起点和规则，在视图里看着它变，满意了按回车留下结果。
::

::learn 本章你会学到
- `DiffGrowth`：差异生长，一条线长成弯曲的图案
- `GrowthRibbon`：把一条线升成一道波浪形的墙
- `FoldedShell`：中心线变成折板，再拱成壳
- `EqualDistance`：沿曲面等距划分，做成线、彩色条带或凸条
- `Membrane`：粗网格张成膜，可加锚点、开洞、切开、桥接，接到已有的面
- `FlatPanels`：用少数几种平板铺满曲面
- 怎样用 `MaxPoints`、`Seed` 让结果可以重复
::

::hero generative/hero.png
从一个小圆长出来的线，再用 GrowthRibbon 升成一道 14 高、带波浪的墙：像一片珊瑚，或一个迷宫一样的展厅平面。
::

## Generative 页

::step {lang}/generative_tab.png frame
Generative 页上有六个命令：

- ((1)) 差异生长；
- ((2)) 生长波浪带；
- ((3)) 等距划分；
- ((4)) 平板化；
- ((5)) 折板壳；
- ((6)) 膜结构。
mark 42,82,26 1
mark 106,82,26 2
mark 170,82,26 3
mark 234,82,26 4
mark 298,82,26 5
mark 362,82,26 6
::

::tip 这一章的显示
长出来的线从正上方用 Pen 显示来拍；波浪带和折板壳是曲面，用浅灰的 Balloon 显示来拍，起伏看得清楚。
::

## 差异生长

::grid4
generative/circle.png | 起点：一个半径 30 的圆
generative/grow_short.png | 长到 500 个点
generative/grow_long.png | 长到 1200 个点，铺满了画面
generative/hero.png | 500 个点的那条线，升成一道墙
::

::step generative/grow_short.png
画一个圆，选中它，开始生长：

```
Circle 0,0,0 30
DiffGrowth InsertDistance=4 RepulsionRadius=14 MaxPoints=500 Seed=2
```

视图里的线马上动起来：线上相邻两点隔得太远（超过 `InsertDistance`）就在中间加一个点，线就变长了；每个点又会推开离它近于 `RepulsionRadius` 的点，线就弯折起来，不会交叉。按 [[Enter]] 把当前这一刻留下来，成为一条曲线。
::

::step generative/grow_long.png
长得越久，图案越密、越大。`MaxPoints` 是点数的上限，到了就停：同样的 `Seed` 和 `MaxPoints`，结果每次都一样。

- `RepulsionRadius` 大，弯折就粗、间距就宽；`InsertDistance` 小，线更细腻；
- 点命令行上的 `Boundary` 选项，再点一条闭合曲线，线就只在它里面长；`Obstacles` 选项让它绕开另一些曲线；
- 开放的曲线也能长，`FixEnds=Yes` 让两端不动；
- 生长时在视图里拖动，可以推、拉、捏它（`Disturb`），[[Space]] 暂停；
- `Output=Curve` 得到一条光滑的 NURBS 曲线，`Polyline` 得到多段线。
::

## 生长波浪带

::pair
generative/ribbon.png | 一个圆上的波浪带：高 40，两层正弦波
generative/hero.png | 长出来的线上的波浪带：高 14
::

::step generative/ribbon.png
`GrowthRibbon` 把一条平面曲线升成一张带子：底边在原来的位置，顶边升到 `Height`，同时沿法线按两层正弦波来回偏移：

```
Circle 0,0,0 70
GrowthRibbon Height=40 WaveAmplitude=12 Wavelength=70 Wave2Amplitude=4 Wavelength2=22
```

运行后点一下圆（或给出它），回车。`WaveAmplitude`、`Wavelength` 是大波的幅度和波长，`Wave2...` 是叠在上面的小波。线弯得紧的地方波会自动变小，免得顶边自己交叉。
::

::step generative/hero.png
放在长出来的线上，就是本章开头那一张：

```
GrowthRibbon Height=14 WaveAmplitude=3 Wavelength=24 Wave2Amplitude=1 Wavelength2=9
```

得到的是一张曲面，加上它的上下两条边线（`EdgeCurves=Yes`），可以接着加厚、放样或者切开。
::

## 折板壳

::pair
generative/folded_lines.png | 两条交叉的中心线，生成的折板壳（Pen 显示：看得清每一道折）
generative/folded.png | 同一个壳的 Balloon 显示
::

::step generative/folded.png
`FoldedShell` 从平面上的几条中心线开始：每条线变成一条宽 `Width` 的带子，横着分成 `Folds` 片，山折、谷折交替；线和线相交的地方自动接起来；然后一个往上的力把整个网推起来，拱成一个壳：

```
Line -120,0,0 120,0,0
Line 0,-90,0 0,90,0
FoldedShell Width=50 Folds=8 Segments=18 Iterations=300
```

选中两条线再运行，回车留下结果。

- `Force` 越大拱得越高；`RidgeStiffness`、`ValleyStiffness` 越小越容易拱起；
- `Supports=Ends` 只把带子的端点固定在地上，`Pick` 自己点支点；
- `Iterations=Live` 一直算、边看边改，给一个数只算这么多步；
- `Output=SubD`（默认，折线是 SubD 的折痕）、`Mesh`、`Surfaces` 或 `Lines`。
::

## 等距划分

::grid4
generative/equal_base.png | 起点：一张起伏的曲面
generative/equal_lines.png | Lines：贴在面上的等距线
generative/equal_strips.png | Strips：红白两色的条带
generative/equal_relief.png | Relief：圆断面的凸条
::

::step generative/equal_strips.png
先用三条曲线放样出一张起伏的曲面：

```
InterpCrv -100,-70,0 -40,-70,45 30,-70,10 100,-70,50 Enter
InterpCrv -100,0,35 -40,0,-10 30,0,50 100,0,5 Enter
InterpCrv -100,70,5 -40,70,50 30,70,0 100,70,40 Enter
SelAll
Loft Enter
```

选中曲面，运行 `EqualDistance`，在面上点两三个起点。每个起点向外一圈圈等距地扩开，这个距离是**沿着表面走**的，不是直线距离；两个起点的圈相遇的地方自然折出尖角。

- 再点一次已有的起点就去掉它；
- 拖视图里的箭头，或拖面板上的 `Spacing` 滑杆，改间距；
- `Output` 选 Lines（线）、Strips（条带）或 Relief（浮雕）；
- 按 [[Enter]] 生成。
::

::step generative/equal_relief.png
`Strips` 的每一条都是独立的网格，可以单独选、删、换颜色；相邻两条的边完全重合。`BandWidth` 小于 100 会在条间留缝，`Thickness` 让每条成为有厚度的实体，`Colors` 最多 12 种颜色轮流用。

`Relief` 是一整张面，每隔一条凸起来：`Height` 是高度，小于 0 就成了凹槽；`Profile=Round` 的断面是圆的。
::

::tip 双击再编辑
双击做出来的任意一条，就回到编辑状态：起点、间距、颜色都还在，改完按回车，旧的一组换成新的。存盘以后重新打开也可以。
::

## 膜结构

::grid4
generative/membrane_base.png | 起点：8 × 5 格的粗网格
generative/membrane_anchors.png | 加四个锚点，拖箭头抬高两个
generative/membrane_tent.png | 回车以后：一张光滑的 SubD
generative/membrane_holes.png | 再编辑：开两个洞，边缘收直一点
::

::step generative/membrane_anchors.png
`Membrane` 把一张粗网格、SubD 或曲面当成一块有弹性的布，固定几个锚点，让其余部分自己绷紧。先做一张粗网格：

```
MeshPlane XFaces=8 YFaces=5 0,0,0 160,100,0
```

选中它，运行 `Membrane`。四个角已经是锚点。（方盒会固定它的八个角，圆管会把两头的口整圈固定，中间收出腰；关掉“整圈固定圆口”就只固定圈上的点，口边会凹成弧形。）然后：

- 在膜上点一下加一个锚点，它会落在最近的网格线交点上，尖顶才匀称（要点在别处，就关掉“锚点吸到网格交点”）；点已有的锚点去掉它；
- 拖蓝色圆点移动锚点，拖它的箭头抬高或放低；
- 面板上调“弹性”：越大收得越紧；“边缘张紧”让自由边更直；“密度”是每个粗格分几份；“每格 SubD 面数”是生成以后的分法，默认 2，面少，好接着编辑，也能切换平滑和多边形显示；
- 按 [[Enter]] 生成，粗网格会隐藏起来。
::

::step generative/membrane_tubes.png
面板最上面的“点击”决定在膜上点一下做什么：

- `HoldEdge`：点外边或里面的线，一节一节地固定，再点一次放开；
- `Hole`：点一个面开洞，`HoleSize` 是洞的大小；相邻的面都点上就连成一个大洞，勾上“取整片平面”一下开一整片（比如圆柱的盖子）；
- `Cut`：点两个面之间的边，把膜切开；切开后两侧都是开放边，可以拿去桥接；
- `Bridge`：在一条边上点要连的几节，再到另一条边上点几节，按 [[Enter]] 连成一整张膜；固定和桥接都是一节一节地点，勾上“取整条边”就一次点一整条。洞总是整个点，点完第二个就连上。虚线显示哪一头会接到哪一头，接反了就点 `Join the Other Way Round`；`Bridge rows` 是桥上分几排面。图里是上下两张网格，各开两个洞再桥接，洞之间就成了管子。

要加第二块，点“再加一块...”，选已有的网格或曲面，也可以直接画一个新的：画完会自动回到膜，新的那块已经选好，按 [[Enter]] 就加进来。
::

::step generative/membrane_wall.png
`Attach` 把膜的一条边接到已有的曲面、SubD 或网格上：先点膜的边，再点那个物件的开放边。膜会顺着那张面的方向伸出去，再慢慢弯成自己的形状，`TransitionWidth` 是弯过来的宽度。`Join=Yes` 时两者组合成一个物件。
::

::tip 一步一步退
改膜的时候按 [[Cmd]]+[[Z]] 只退一步，不会整个回到最初的面。按 [[Enter]] 生成以后也一样，刚才加锚点、拖锚点的每一步都能接着退。
::

::tip 锚点一直都在
双击做好的膜，锚点和参数都还在，可以接着改；存盘以后也行。如果要用别的命令直接改它的形状（显示控制点、切割等），Sophicfire 会先问：选 `Convert` 就转成普通的几何，按回车就不动它。
::

## 平板化

::grid4
generative/equal_base.png | 起点：一张起伏的曲面
generative/flat_type.png | 8 种板，每种一个颜色
generative/flat_gap.png | 按缝隙着色：越蓝越宽
generative/flat_list.png | 旁边的板型清单
::

::step generative/flat_type.png
双曲面的屋顶或立面，如果每块板都不一样，加工会很贵。`FlatPanels` 只用几种平板铺满它：同一种板完全相同，只是方向和位置不同，配不上的误差留给板缝。

选中曲面、多重曲面或 SubD，运行 `FlatPanels`，视图里马上能看到结果，在右侧面板里调：

- `Size` 是板的边长；单张曲面也可以直接给 `UCount` 和 `VCount`；
- `Types` 是最多几种板型，`Gap` 是允许的最小缝隙；
- `ColorBy=Gap` 按缝隙着色，窄于要求的地方是红色；
- `Thickness` 大于 0 时做成实体。

缝隙太不均匀，先增加 `Types`，再减小 `Size`。按 [[Enter]] 生成。

不知道该用几种板，点面板里的**推荐板型数和大小**。它试算约三十种组合，给出综合最好、板型最少、压条最窄三个方案，选一个，视图马上更新。
::

::step generative/flat_list.png
`List=Yes` 会在模型旁边按实际大小画出每种板，写着编号、数量和四条边的长度。被修剪边切到的板单独成块，各不相同，不算在板型里。双击任意一块板，可以回来改参数。
::

::step generative/flat_frame.png
面板里还能加上构造层次：

- `Frame`：板缝下的龙骨框架；
- `CoverStrips`：板缝上的盖缝压条；`Lining` 让压条沿洞口折下一圈内壁，落到板面，把侧面的缝封住；`EdgeBand` 给曲面最外圈收边；
- `Fixings`：板背后的垫块，和穿过板缝、连接压条与框架的连接件。

板缝有宽有窄，压条和框架用来遮住它，所以它们自己处处同宽，外边缘也一样。宽度自动计算，刚好能盖住每一块板的边；板型越少、缝越不均匀，压条就越宽。面板下方会写明“板缝全部盖住”和最小宽度。自己改得太窄，露出来的板边在视图里变成红色；点**恢复自动宽度**可以改回来。
::

::step generative/flat_back.png
从背面看：深色的是龙骨框架，棕色的小块是垫块和连接件。这些用来推敲设计和表达构造，不代表受力、固定和防水已经算过。
::

::tip 和 Panelize 的区别
`Panelize` 的每块板都贴合自己那一格，几百块板就有几百种形状。想减少板型，用 `FlatPanels`。
::

::tip 实时的命令和回车
前三个命令在运行时会一直算、一直更新视图，选项可以边看边改。[[Enter]] 留下当前的结果，[[Esc]] 什么都不留。结果出来以后就是普通的曲线、曲面或 SubD。
::

::ai 让 AI 来做
AI 通过 MCP 运行这些命令时，看不到动画，所以要给出能停下来的条件：`DiffGrowth` 给 `MaxPoints`，`FoldedShell` 给 `Iterations` 的数字，再回车留下结果。同样的 `Seed` 和 `MaxPoints` 能得到同样的图案，方便以后重做。
::

::recap 小结
- `DiffGrowth`：线不断加点、互相推开，长成弯曲的图案；`MaxPoints` 和 `Seed` 让它可重复。
- `GrowthRibbon`：把一条平面曲线升成一道两层波浪的墙。
- `FoldedShell`：中心线变成山谷交替的折带，往上推成折板壳。
- `EqualDistance`：从起点沿表面等距划分，做成线、条带或浮雕；双击可以再编辑。
- `Membrane`：锚点之间绷紧的弹性膜，能开洞、切开、桥接、接到已有的面；双击接着改。
- `FlatPanels`：少数几种平板铺满曲面，误差由缝隙吸收；能推荐板型数，能加龙骨框架、压条和连接件；双击可以再改。
- 都是边算边看，[[Enter]] 留下结果。
::

**练一练**：画一个 200 × 120 的矩形当边界，再在里面画一条短直线。运行 `DiffGrowth FixEnds=Yes MaxPoints=800`，点那条直线，再点命令行上的 `Boundary` 选项、点矩形，让直线在矩形里长满；然后用 `GrowthRibbon Height=10` 把它升成一道墙。
