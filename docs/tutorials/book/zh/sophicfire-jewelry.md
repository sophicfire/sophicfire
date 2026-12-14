---
book: Sophicfire 教程
chapter: 25
title: Jewelry：戒指、宝石、镶口
kicker: 先一件一件做零件，再一步做出整件首饰
---

::lead
首饰的尺寸以毫米计，零件小，规矩多：手寸是标准表里查的，宝石的比例有行规，爪要多粗、包镶的边要多厚，铸造时都有下限。Jewelry 页把这些规矩写进了命令：给手寸，它画出内圈；给切工和大小，它做出宝石并算出克拉；给宝石，它长出爪、包镶和切座的刀。零件都会做了，`JewelryPiece` 一步做出整件，还能整件重做成别的手寸。
::

::learn 本章你会学到
- “首饰”页（Jewelry）上的按钮分成哪几组
- `Gem`：十二种切工，尺寸和克拉
- 镶口：`Prongs` 爪镶、`Bezel` 包镶、`GemCutter` 切座
- 从零件做一枚戒指：`RingSize`、`RingShank`、`GemsOnCurve`
- `JewelryPiece` 一步做整件，`Edit` 换手寸；`JewelryStyle` 按风格做
- 名字吊坠和链扣：`NamePendant`、`Clasp`
::

::hero jewelry/hero.png
本章做到的两枚戒指：左边一枚光环镶（中间 6.5 mm 圆钻，一圈小钻围着），右边一枚四爪单钻。两枚都是一行 `JewelryPiece`。
::

## 首饰页

::fig {lang}/jewelry/jewelry_tab.png frame
“首饰”页（英文界面叫 Jewelry）在“积木”页后面。菜单栏里也有一个“首饰”菜单，内容一样。
::

::step
最左边带文字的大按钮是“首饰风格”（`JewelryStyle`）：打开首饰窗口，先看图挑类型和风格。其余按钮从左到右分四组：

- **戒指**：`RingSize` 手寸（画内圈）、`RingShank` 戒臂
- **宝石**：`Gem` 一颗宝石、`GemOnSurface` 点在面上放宝石、`GemsOnCurve` 沿线排宝石、`Pave` 在面上铺满小钻
- **镶口和检查**：`Prongs` 爪、`Bezel` 包镶、`GemCutter` 切座的刀、`GemReport` 宝石清单、`MetalWeight` 金属重量
- **整件**：`JewelryPiece` 一步做整件、`Chain` 链子、`Clasp` 链扣、`NamePendant` 名字吊坠、`NameRing` 名字戒指
::

::tip 单位是毫米
首饰命令按毫米算。文件的单位不是毫米时，长度会换算过去，命令行会提醒一句。本章的例子都在默认的毫米文件里做。
::

## 宝石：十二种切工

::hero jewelry/cuts.png
同一个命令、十二种切工：圆、椭圆、梨形、马眼、心形、公主方、垫形、阿斯切、祖母绿、雷地恩、长阶梯（baguette）、三角。
::

::step
`Gem` 在工作平面上放一颗宝石，台面朝上。点一下放的位置，或者直接打坐标：

```
Gem Cut=Round Size=5 0,0,0
Gem Cut=Oval Size=4 Length=6 9,0,0
```

`Size` 是宽，`Length` 是长（圆形、方形只看 `Size`）。命令行回一句：切工、尺寸、台面和冠部的比例，还有克拉，例如：

```
Round 5 x 5 mm ... Diamond: 0.498 ct
```
::

::step
比例用选项改：`Table`（台面占宽的多少）、`Crown`（冠高）、`Girdle`（腰厚）、`Pavilion`（亭深），都是宽的比例；`Stone=` 换宝石的种类，克拉跟着密度变。

`Size`、`Length`、比例这些会记到下一次，`Cut` 每次最好写上。
::

## 镶口：爪、包镶、切座

::pair
jewelry/prongs.png | `Prongs`：四根圆爪抱住一颗 6 mm 的钻
jewelry/bezel.png | `Bezel`：一圈包边，上沿往里收一点压住宝石
::

::step jewelry/prongs.png
先做一颗宝石，选中它，再运行：

```
Gem Cut=Round Size=6 0,0,0
Prongs Count=4 Diameter=0.8
```

爪沿宝石的腰均匀分布，顶端高过台面一点。`Shape=Claw` 或 `V` 换爪的形状，`Count=6` 六爪。
::

::step jewelry/bezel.png
包镶同样是先选宝石：

```
Bezel Thickness=0.6 Lip=0.25
```

`Thickness` 是边的厚度，`Lip` 是上沿往里压多少。
::

::step jewelry/cutter.png
宝石要嵌进金属里，得先在金属上切出座。`GemCutter` 给每颗选中的宝石做一把刀：上面一段让出台面，中间是宝石本身加一点间隙，下面一段通孔（透光，也方便清理）。图里把刀抬高了，好看清它的样子。
::

::step jewelry/seat.png
刀放回原处，选中板和刀，`BooleanDifference`，座就切好了。宝石抬起来是为了看座的形状，放回去正好卡住。
::

## 一枚戒指：手寸、戒臂、一排石

::hero jewelry/gems_on_curve.png
美国 7 号的 D 形戒臂，顶上排五颗 2 mm 的小钻。三条命令。
::

::step jewelry/ringsize.png
戒指立着画比较顺手：先把工作平面转到右视图（`CPlane World Right`），再画手寸：

```
CPlane World Right
RingSize Standard=US Size=7 0,0,0
```

画出来的是戒指的内圈，命令行回 `US 7: inside diameter 17.32 mm`。`Standard=` 可以是 US、EU、UK、JP、HK、CN，也可以直接给内径。
::

::step jewelry/shank.png
选中内圈，做戒臂：

```
RingShank Profile=D Width=3 Thickness=2
```

`Profile` 是戒臂的截面：D 形、平、圆、刀边、方，或者选一条你自己画的曲线（`Curve`）。内圈和戒臂之间有历史：对内圈再跑一次 `RingSize` 换号，戒臂跟着变。
::

::step
在戒臂顶上画一段弧，沿它排石：

```
Arc 0,0,0 -5.33,9.23,0 -60
GemsOnCurve Cut=Round Size=2 Gap=0.2
```

宝石按 `Gap` 留缝，排满整条线，台面朝外，站在下面的戒臂上。`SizeTo=` 让宝石从头到尾渐变大小。
::

::tip 量一量
- `MetalWeight Metal=18KY`：选中的实体按金属密度算克数；`AllMetals=Yes` 一次列出所有金属。
- `GemReport`：按切工和尺寸列出所有宝石、颗数和克拉，`CSV=路径` 存成表格。
::

## 一步做整件

::pair
jewelry/solitaire.png | `JewelryPiece Type=solitaire`：7 号、6.5 mm 中心石、18K 黄金
jewelry/solitaire_edit.png | 选中它，`JewelryPiece Edit RingSize=US:9 Centre=8`：同一件，重做成 9 号、8 mm
::

::step jewelry/solitaire.png
一行做一整件：

```
JewelryPiece Type=solitaire RingSize=US:7 Centre=6.5 Metal=18KY
```

回话里有手寸、零件数、金属的克数、宝石的克拉，还有这一类首饰的几条“认得出”的标准是不是都满足（只有一颗石、石头抬得够高、至少四爪……），以及铸造时太薄的地方。

每个零件都是单独的物体，名字写着它是什么（例如 `Jewel/…/prong`），整件是一步撤销。
::

::step jewelry/solitaire_edit.png
整件选中，`Edit` 带上要改的值，原地重做：

```
JewelryPiece Edit RingSize=US:9 Centre=8
```

`Read` 读回这件的参数。`Sizes=US:5,US:6,US:7` 一次做一组不同手寸并排放。`JewelryPiece List` 列出所有类型：戒指、吊坠、耳饰、手镯、胸针。
::

::step jewelry/halo.png
换一个类型就是另一件：

```
JewelryPiece Type=halo RingSize=US:7 Centre=6.5 Metal=18KW
```
::

::step jewelry/art_deco.png
`JewelryStyle` 按时期和工艺的风格做：装饰艺术、新艺术、爱德华时期、花丝、粒珠……

```
JewelryStyle Style=art-deco Piece=Pendant
```

这是一枚装饰艺术风格的吊坠：阶梯状的底板、成排的长阶梯小石、祖母绿切的中心石。`JewelryPiece Style=art-deco` 把同样的风格做法加到一件整件上。
::

::fig {lang}/jewelry/jewelry_window.png frame
不带选项运行 `JewelryStyle`，打开 Jewelry 窗口：左边勾选类型和风格（最多八个），中间并排看现成的预览图，下面读说明，选好一个再点“做到模型里”。看图的时候模型不变。
::

## 名字和链扣

::pair
jewelry/name_pendant.png | `NamePendant Text="Mira"`：连笔字母长成一整块，两头各一个挂环
jewelry/clasp.png | `Clasp Type=Toggle State=Open`：T 字扣，打开的样子
::

::step jewelry/name_pendant.png
```
NamePendant Scale=Jewelry Text="Mira" Hand=Script Backing=Joined
```

命令会检查笔画：太细的、会被填死的小孔、会粘在一起的缝，都说出在哪里、差多少。`Backing=Bar` 字站在一根横条上，`Plate` 字凸在一块板上。`NameRing` 把字刻进（或凸出在）戒圈上。
::

::step jewelry/clasp.png
```
Clasp Scale=Jewelry Type=Toggle State=Open
```

链扣的大小按它要扣的链子定。先选中一条 `Chain` 做的链子再运行，扣就装在链子两头。`Type` 有龙虾扣、弹簧圈扣、T 字扣、盒扣。
::

::ai 让 AI 来做
AI 客户端用 `run_command` 跑同样的命令行。`get_guide topic=jewelry` 是给 AI 看的首饰做法；`describe_command JewelryPiece` 给出全部选项。做完以后用 `check checks=["style_fit"] style=solitaire kind=jewelry` 量一量这件首饰是不是“认得出”，用 `check` 的 `jewelry_ready` 看能不能铸造。
::

::recap 小结
- 零件：`RingSize` → `RingShank` → `Gem` / `GemsOnCurve` → `Prongs` / `Bezel` → `GemCutter` 切座。
- 整件：`JewelryPiece Type=... RingSize=... Centre=... Metal=...`，`Edit` 原地重做，`Read` 读回。
- 风格：`JewelryStyle Style=...`，不带选项打开 Jewelry 窗口。
- 量：`MetalWeight` 克数，`GemReport` 宝石清单。
::

**练一练**：做一枚三石戒指（`Type=three-stone`），6 号，中心石 6 mm，铂金（`Metal=Pt950`）；然后用 `Edit` 把它改成 8 号，看回话里金属重了多少克。
