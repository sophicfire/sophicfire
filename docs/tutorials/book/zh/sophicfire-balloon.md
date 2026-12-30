---
book: Sophicfire 教程
chapter: 24
title: 气球：圆头管和充气
kicker: 点几下就是一根气球；断开、连接、补间、阵列；一条轮廓线鼓成一个枕头
---

::lead
气球动物是一根根两头圆的管子盘出来的。Balloon 页让你用同样的办法造型：在平面上或已有的气球上点几个点，就得到一根圆头管；管子能断开、连起来、在两根之间补出几根、绕中心阵列、镜像、上色。另一种气球是真的“充气”：一条闭合的轮廓线，像两片布缝在一起再打气，鼓成一个枕头。做出来的都是 SubD，可以接着用 SubD 的命令。
::

::learn 本章你会学到
- `BalloonTube`：点点成管，贴着已有的气球接上去
- `BalloonArray`、`BalloonMirror`、`BalloonTween`：成组地复制
- `BalloonColor` 和 Balloon 显示
- `BalloonBreak`、`BalloonJoin`：断开和连接
- `Inflate`：把一条轮廓线充气
::

::hero balloon/hero.png
一只气球小狗：九根管子，身体、脖子、四条腿、尾巴、两只耳朵。后画的管子点在已有的管子上，自动贴着它接上。
::

## Balloon 页

::step {lang}/balloon_tab.png frame
Balloon 页上的按钮：

- ((1)) 气球实验室（一个画管的模式）和气球面板；
- ((2)) 画管、断开、连接；
- ((3)) 补间、阵列、镜像、上色；
- ((4)) 充气；
- ((5)) Balloon 显示：浅灰的影棚背景，光亮的气球表面。
mark 74,82,26 1
mark 234,82,26 2
mark 458,82,26 3
mark 618,82,26 4
mark 682,82,26 5
::

::tip 这一章的显示
这一章的图都用 Balloon 显示来拍。它只是视图里的一种显示模式，不是渲染：气球的光泽和反射只在屏幕上。
::

## 画一根气球管

::step balloon/tube.png
`BalloonTube` 每点一下是管子中线上的一个点，回车结束：

```
BalloonTube Radius=5 0,0,0 20,0,25 45,0,30 60,0,10 Enter
```

管子是一个 SubD，两头是圆头；中线曲线也留着，改中线管子跟着变。

- `Curve=` 选中线怎么穿过这些点（`CatmullRom`、`Centripetal`、`Chordal`）；
- `Plane=` 选在哪个平面上点（工作平面、XY、XZ、YZ），`Offset` 把平面抬高；
- `SnapToBalloons=Yes`（默认）：点在已有的气球上时，点贴着它的表面，新管子就接在上面；
- `Closed=Yes` 闭合成一个环。
::

## 气球工作台：转换之后还能再改

::step
`BalloonLab`（Balloon 页的第一个按钮）是用鼠标做气球的地方：画管、拖点、移动、断开、连接都很轻快，回车“转换”以后才变成 SubD 管和中线。

转换过的气球可以随时放回来改：

- 选中气球，点 Balloon 面板里的“编辑点 E”（或面板顶上的“在工作台里编辑选中的气球”）；
- 已经在工作台里时，用“选择”“编辑点”“整体移动”或“打断”直接点它；
- 改粗细：选中气球，在面板里改“半径”（直径的一半），气球马上变；选中几个就一起改；
- 改完再按回车转换。改的还是原来的物体，图层、名字和编号都不变；在工作台里删掉的，转换时从模型里删掉。

做左右对称的形状：在面板的“对称”里点亮 X（或按 [[X]] 键），视图里出现红色虚线框，就是对称面。这以后只管一边：

- 画一根，另一边同时出一根；拖点、整体移动、改半径和颜色、断开、连接、删除，两边一起变；
- 点落在对称面附近时会吸到面上，正中的身体只做一根，移动时也一直在正中；
- 模型不在原点时，选中身体，点“对准选中的”，对称面就穿过它的正中；
- Y、Z 是另外两个方向，可以同时开。再点一次关掉，之后两边各改各的。

已经画好一边的：选中气球，用 `Mirror`（或面板里的“按直线镜像”），点镜像线的起点和终点，副本会先预览出来；按住 [[Shift]] 线是直的。面板的 X、Y、Z 是过“中心”镜像。

做错了按 [[Cmd]]+[[Z]]。离开工作台再回来也能接着撤销；转换以后按 [[Cmd]]+[[Z]]，气球会回到工作台里。

不想要这次的修改，就选“丢弃…”，物体还是原来的样子。锁定的气球，和手工捏变形了的气球，不会放进工作台。
::

## 成组地复制：阵列、补间、镜像

::pair
balloon/array.png | BalloonArray Mode=Polar Count=6：绕 Z 轴六根
balloon/color.png | BalloonColor：每根一个颜色
::

::step balloon/array.png
`BalloonArray` 在一排或绕一个中心复制气球。什么都不选时运行它，才能先给选项：

```
BalloonArray Mode=Polar Count=6 Axis=Z
```

然后选中那根管子，回车。`Count` 包括原来那根；`Mode=Linear` 时用 `Axis` 和 `Spacing` 排成一排。
::

::step balloon/color.png
`BalloonColor` 给气球上色，`Color=` 是调色板上的 1 到 12 号，或者 `#rrggbb`：

```
BalloonColor Color=3
```

选一根管子，回车。下一根新画的管子也会是这个颜色。
::

::pair
balloon/tween_ends.png | 两根管子：一根细而拱，一根粗而平
balloon/tween.png | BalloonTween Count=2：中间补出两根，形状和粗细逐渐过渡
::

::step balloon/tween.png
`BalloonTween` 在两根管子（或两个球）之间补出几根，从一根逐渐变成另一根：

```
BalloonTween Count=2
```

选中两根管子，回车。`BalloonMirror Axis=X Center=0,0,0` 按一个平面镜像出一份，做对称的耳朵、翅膀最方便。
::

## 断开和连接

::step
- `BalloonBreak`：在一根管子上点一下，从那里断成两根，断口两边各长出圆头（像气球扭了一下）。闭合的环断开后变成一根开放的管子。
- `BalloonJoin`：选两根开放的管子，把最近的两头连起来；`Bridge=Straight` 直接连，`Tangent` 顺着两头的方向弯过去。只选一根时，把它首尾连成环。
::

## 充气

::hero balloon/inflate.png
一个五边形充气以后：边缘是缝线，中间鼓起来，像一个枕头。
::

::step balloon/inflate.png
先画一条闭合的平面曲线，选中它，再充气：

```
Polygon NumSides=5 0,0,0 70,0,0
Inflate Pressure=1.2 Iterations=300 Enter
```

`Inflate` 把轮廓线围出的平面当成上下两片布，沿边缝起来，按压力往外鼓，同时用弹簧拉住布，不让它无限伸长。

- `Pressure` 越大鼓得越高，`Stretch` 是布能伸长多少；
- `Iterations=Live`（默认）一直算，直到稳定，你可以边看边改；给一个数就只算这么多步；
- `Thickness=0` 得到一张封闭的面。

结果是一个 SubD，边上的缝线是折痕。气球字、充气枕头、软垫都这样做。
::

::ai 让 AI 来做
气球的命令都能写成一行：`BalloonTube` 后面跟中线的点，其余的命令先选物体再运行。`describe_command BalloonTube` 列出所有选项。做一个气球动物时，AI 先排好每根管子的中线（身体、腿、头），按从大到小的顺序画，后画的点在先画的管子上，就会自动接上；画完用 `get_scene` 检查每根管子的位置。
::

::recap 小结
- `BalloonTube` 点点成管，点在已有气球上自动接上。
- `BalloonLab` 用鼠标做气球；转换过的气球选中后可以放回去再改。
- `BalloonArray`、`BalloonMirror`、`BalloonTween` 成组复制，`BalloonColor` 上色。
- `BalloonBreak` 断开，`BalloonJoin` 连接或连成环。
- `Inflate` 把闭合轮廓线充气成一个枕头形的 SubD。
::

**练一练**：做一朵花。画一根短的弯管当花瓣，`BalloonArray Mode=Polar Count=8 Axis=Z` 绕中心复制八片；中心用 `Circle` 画一个小圆，`Inflate` 充气当花心；最后用 `BalloonColor` 给花瓣和花心各上一种颜色。
