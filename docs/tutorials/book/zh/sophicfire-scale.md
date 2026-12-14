---
book: Sophicfire 教程
chapter: 27
title: 通用尺度工具：一套工具，四种尺度
kicker: 同一个做法，放在首饰、产品、雕塑、建筑上，数字不同
---

::lead
在戒指上沿边排一圈小钻，和在立面上沿一条线排一排圆窗，是同一件事；给宝石做爪，和给玻璃幕墙做驳接爪，也是同一件事。差别只在数字：钻 2 mm，窗 1 m；爪 0.7 mm 粗，驳接臂 60 mm。Scale Tools 页的十四个命令把“做法”和“数字”分开：做法写在命令里，数字按尺度（`Scale=`）给默认值，你随时可以改。
::

::learn 本章你会学到
- `Scale=` 是什么，`Auto` 怎么挑尺度
- 放东西：`PlaceAlong`、`Pack`、`Hold`、`CutFor`
- 做表面：`Ornament`、`TextOn`、`Dome`、`Lattice`、`Relief`
- 改大小、站得住、做得出来：`ScaleKeep`、`ScaleTo`、`Balance`、`Hinge`、`MakeReady`
::

::hero scale/lattice_arch.png
一块 3 × 2 m 的立面格栅：`Lattice Scale=Architecture Pattern=Hex`。同一个命令换成 `Scale=Jewelry`，就是一块 30 × 20 mm 的镂空金片。
::

## 通用尺度工具页

::fig {lang}/scale/scale_tab.png frame
“通用尺度工具”页（英文界面叫 Scale Tools）在“首饰”页后面。工具菜单 > 通用尺度工具里有同样的十四项。
::

::step
从左到右：

- **放**：`PlaceAlong` 沿线放、`Pack` 在面上铺满、`Hold` 固定（爪、包边、托、座）、`CutFor` 给放的东西开洞
- **改大小**：`ScaleKeep` 放大缩小时某些零件保持尺寸、`ScaleTo` 按重量、体积、面积、占地或长度缩放、`Balance` 重心和站不站得住
- **表面**：`Ornament` 沿线重复的花边、`Relief` 图片变浮雕、`Lattice` 蜂窝或泰森多边形镂空、`TextOn` 贴着面的字、`Dome` 穹顶
- **装配和制作**：`Hinge` 合页、`MakeReady` 准备制作（打印、铸造、切割）
::

## 尺度：Scale=

::pair
scale/lattice_jewelry.png | `Scale=Jewelry`：2.5 mm 的格子、0.6 mm 的筋、0.8 mm 厚
scale/lattice_arch.png | `Scale=Architecture`：0.5 m 的格子、60 mm 的框、50 mm 厚
::

::step scale/lattice_jewelry.png
每个命令都有 `Scale=` 选项：Auto、Jewelry、Product、Sculpture、Architecture。它只决定**默认的数字**，不改做法：

```
Rectangle 0,0,0 30,20
Lattice Scale=Jewelry Pattern=Voronoi
```

`Auto` 按你选的东西有多大、文件是什么单位来挑：小于 80 mm 是首饰，小于 1.5 m 是产品，米制文件里更大的是建筑，其余 12 m 以下的是雕塑。挑中的尺度记到下一次。
::

::step scale/lattice_arch.png
同样的命令换个尺度，在一块 3000 × 2000 的矩形上：

```
Rectangle 0,0,0 3000,2000
Lattice Scale=Architecture Pattern=Hex
```

命令行回：

```
1 lattice (Hex, 37 openings, cell 500 mm,
frame 60 mm, 50 mm thick)
```

想要别的数字，直接写：`Cell=300 Frame=40`。数字选项每次都从尺度的默认值开始，所以要的值每次写上。
::

::tip 数字从哪来
各尺度的默认值都写在 `data/scales.json` 里：材料、最小壁厚、间隙、爪的粗细、字的高度……命令的回话会说用的是哪个尺度。
::

## 放东西

::hero scale/place_jewelry.png
`PlaceAlong` 沿一个半径 10 mm 的圆排了 27 颗 2 mm 的小钻。
::

::step
选中曲线，运行：

```
Circle 0,0,0 10
PlaceAlong Scale=Jewelry Size=2 Gap=0.3
```

放的东西可以是尺度自己的件（首饰是圆钻，产品和建筑是圆片，雕塑是半球），也可以是你选的任何物体或块（`Piece=Pick`）。`SizeTo=` 渐变大小，`At=Crossings` 放在曲线交叉的地方（网壳的节点），`Avoid=Pick` 躲开门窗。
::

::step scale/hold.png
`Hold` 给放好的东西做固定件。在一块 1.5 m 见方、12 mm 厚的玻璃上：

```
Box 0,0,0 1500,1500,0 12
Hold Scale=Architecture Style=Prongs
```

建筑尺度的“爪”是四个 60 mm 的驳接件。`Style=Bezel` 一圈包边，`Basket` 爪加一圈横档，`Seat` 一个带矮边的托。
::

::step
另外两个：

- `Pack`：在面、多重面、SubD 或网格上铺满一层件，从小到大填满（戒指上的密钉、产品壳上的散热孔、雕塑上的鳞片、立面上的圆片）。选一个场（`AddField`）一起，件的大小跟着场变。
- `CutFor`：给件开洞，带上尺度的间隙。建筑尺度给一扇门做的是穿墙的洞口，四周留 15 mm 的缝；`Cut=Pick` 直接从选的实体里挖掉。
::

## 做表面

::pair
scale/ornament.png | `Ornament Scale=Jewelry`：戒圈边上一圈 0.5 mm 的米粒珠
scale/text_on.png | `TextOn Scale=Jewelry Text="MIRA" Height=5`：字凸出 0.5 mm
::

::step scale/ornament.png
`Ornament` 沿曲线重复一个花样，整数个刚好排满：

```
Circle 0,0,0 9
Ornament Scale=Jewelry
```

`Motif=` 换花样：`Milgrain` 米粒珠、`Rope` 麻绳、`Beads` 串珠、`Moulding` 线脚、`EggDart` 卵箭饰、`Dentil` 齿饰、`Band` 圆边带，或者 `Pick` 选你自己的件。
::

::step scale/text_on.png
`TextOn` 把字贴在面上，再长成实体：

```
Box 0,0,0 30,10,0 2
TextOn Scale=Jewelry Text="MIRA" Height=5
```

先选中实体，再点字中间的位置（这里输入 `15,5,2`，顶面中间）。`Mode=Engraved` 改成刻进去，`Join=No` 字单独留着。
::

::step scale/dome_jewelry.png
`Dome` 在闭合的平面曲线上起一个穹顶，每一圈都是底的缩放，曲面是准确的 NURBS：

```
Circle 0,0,0 10
Dome Scale=Jewelry
```

`Profile` 有 `Round` 半球、`Low` 低扁、`Pointed` 尖、`Onion` 洋葱顶，或 `Pick` 选你画的轮廓；`Shell` 是壁厚，0 是实心。
::

::tip 图片变浮雕
`Relief Image=Waves` 把一张图（内置的锤纹、波纹、编织、鳞片、点阵，或你的图片文件）沿面铺成浮雕，按尺度定深度和一张图的大小；`Output=Curves` 只描出图的轮廓线。
::

## 改大小、站得住、做得出来

::pair
scale/keep_before.png | 一个 10 mm 的方块，上面一个小零件
scale/keep_after.png | `ScaleKeep Factor=2`：方块放大一倍，小零件保持原样，坐在新的顶上
::

::step scale/keep_after.png
选中两个物体，运行 `ScaleKeep`，再点要保持尺寸的那个零件，回车：

```
ScaleKeep Scale=Product Factor=2
```

戒指换手寸时镶口不变（`RingSize=US:9`）、建筑放大平面时层高和门高不变，都是这一个命令。按名字认得出的零件（宝石、爪、螺丝、门、楼梯……）不用点就保持。
::

::step scale/balance.png
`Balance` 算选中实体的重心：按尺度的材料（首饰 18K 金、产品 ABS、雕塑青铜、建筑混凝土）给出重量，标出重心、铅垂线和支承的轮廓，说站不站得住、倾斜多少度会倒：

```
Box 0,0,0 100,100,0 300
Balance Scale=Product Mode=Stand
```

回话：

```
It stands ... it tips over past 18.4 degrees
```

`Mode=Hang` 算吊起来时偏多少（吊坠）。
::

::step scale/hinge.png
`Hinge` 在两个零件之间做一个合页：轴自动放在它们挨得最近的地方，节一段一段交替分给两边，钻好销孔、放上销。这里盒盖打开了 40°：

```
Box 0,0,0 60,40,0 20
Box 0,0,20.5 60,40,20.5 8
Hinge Scale=Product Open=40
```

先选不动的那个，再选转的那个。
::

::step
最后两个：

- `ScaleTo Target=Weight Value=10`：缩放到给定的重量（或体积、面积、占地、最长边）。
- `MakeReady`：按尺度准备制作。首饰是树脂打印的底板和蜡模铸造树；产品是打印底板和支撑；雕塑是分块、掏空、浇口；建筑是 1:200 的打印模型，平面零件排进激光切割的板。回话是一份报告。
::

::ai 让 AI 来做
这些命令同样能经 `run_command` 调用；节点编辑器里也有同名的节点（`scale.to`、`cut.for` ……）。给 AI 下任务时说清尺度（“做一个产品尺度的……”）比给一串数字更好：AI 写 `Scale=Product`，数字由 Sophicfire 给。
::

::recap 小结
- `Scale=` 只给默认的数字，做法不变；`Auto` 按大小和单位挑。
- 放：`PlaceAlong`、`Pack`；固定：`Hold`；开洞：`CutFor`。
- 表面：`Ornament`、`TextOn`、`Dome`、`Lattice`、`Relief`。
- 大小和制作：`ScaleKeep`、`ScaleTo`、`Balance`、`Hinge`、`MakeReady`。
::

**练一练**：画一个 30 × 20 mm 的矩形，做一块 `Lattice Scale=Jewelry`；再把同样的命令改成 `Scale=Product`，在一个 120 × 80 mm 的矩形上做一块产品格栅，对比两次回话里的格子和筋的尺寸。
