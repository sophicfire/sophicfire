# 细分节点和面贴片（SubD 节点、TileFaces、SaveTile、贴片单元库）

> 内部 ID：`subd.tile_faces`、`subd.save_tile`、`subd.*`
> 入口：SubD 菜单、Mesh 菜单末尾；SubD Tools、Mesh Tools 标签末尾的一个按钮（左键 TileFaces，右键 SaveTile）；命令行；节点编辑器

## 流程

### TileFaces

```text
TileFaces   选细分物件或网格（可预选）→ Enter →
            选项：Tile=<单元名>（输入 Tile 打开带缩略图的单元选择窗口；控制模式或没窗口时直接输入名字）、
                  Thickness=1（单元的厚度，沿点法线）、Offset=0（离开面的距离）、
                  Rotate=0|90|180|270（每块从面的哪个角开始）、RotateAlternate=No（隔一块再转 90°）、
                  FlipAlternate=No（隔一块镜像）、Smooth=No（细分：角点放到极限曲面上，否则用控制网格）、
                  Weld=Yes（相邻单元重合的点焊在一起）、Triangles=Yes（三角面也贴：单元 v=1 的一边收到第三个角）、
                  SplitQuads=No（先把每个面按中心切成四边面：三角面、五边以上的面也贴，边仍对得上）、
                  Align=Yes（每块的起始角转到和邻面同向，u、v 一路走下去）、
                  RandomRotate=No（每块再随机转 90° 的倍数，特鲁谢单元用）、
                  Level=2（焊好后整体 Catmull–Clark 光滑几次，0 到 4；Output=SubD 时不用，细分自己光滑）、
                  Output=Mesh|SubD、DeleteInput=No
            选到 Woven Strip 自动打开 RotateAlternate，选到 Truchet Arcs 自动打开 RandomRotate
            → Enter：每个四边面（和三角面）放进一块单元；结果放在原物件的图层上并选中
```

单元在 0..1 × 0..1 × 0..1 的盒子里：x、y 沿着面走，z 是厚度方向。每个面做一个 8 角的格子：底面 4 角是面的角点沿点法线移 Offset，顶面 4 角再移 Thickness。单元的点 (u, v, w) 用三线性插值放进格子（底面、顶面各做双线性，再沿 w 插值），所以单元盒子的 8 个角正好落在格子的 8 个角上，相邻面的单元沿公共边对齐。

| 情况 | 行为 |
|---|---|
| 五边以上的面 | 跳过，结果消息里说跳过了几个 |
| 镜像（FlipAlternate）或 Thickness 为负 | 单元的面翻回来，结果仍然朝外 |
| “隔一块” | 沿公共边给面染两种颜色（立方体这种染不匀的，按遍历给出的结果） |
| 预览 | 选项阶段画出每个格子的顶面（虚线），改 Thickness、Offset、Smooth 马上看到 |
| 撤销 | 一步 |
| 太多 | 一个物件超过 500 万个点、或光滑后超过 400 万个面就不做，说明原因（调低 Level） |
| 笼子的开放边 | 单元在这条边上的截面自动封口（cap），结果仍是闭合的 |

### SaveTile

```text
SaveTile    选一个网格（或细分物件：用它的光滑网格）→ Enter → 名字 <Tile 1> →
            按包围盒缩放进 0..1 的单元盒子，存到 <设置目录>/tiles/<名字>.json + <名字>.obj
```

设置目录：`DNURBS_SETTINGS_DIR`，否则 `~/Library/Application Support/Sophicfire`。名字只能用字母、数字、空格、- 和 _，不能和内置单元重名。之后 TileFaces 的选择窗口、Tile Unit 节点都能用它。

### 无缝规则（TILE-LIB）

单元是一个低面数的四边面笼子（不是封闭小件），放在 0..1³ 的盒子里。它在盒子四个侧面（x=0、x=1、y=0、y=1）上的开口叫“截面”。

- **规则**：相邻两块沿公共边走向相反，所以一侧的截面点 (t, w) 要和另一侧的 (1−t, w) 一一重合（t 沿边、w 是厚度）。截面对上了，焊接（Weld）后两块就是一个连续的曲面，不是两块贴在一起。
- **三种单元**（`tileSeamCheck` 自动判断，不靠手写标签）：
  - `any`：四个侧面的截面一样，而且左右对称。任何四边面笼子都能接，面怎么转、一个点周围是 3 个还是 5 个面都不影响（比如球形笼子的特殊点）。
  - `grid`：只有相对两侧对得上（斜纹、绳子、蜂窝……有方向）。要靠 Align 让面的 u、v 一路同向，平面、圆柱、圆环这种规则网格上无缝；球这种走向接不上的笼子会在走向断开的地方留开口（检查里列出）。
  - `standalone`：碰不到侧面（链甲环、鳞片、钉）。每个面一件独立的闭合小件；链甲环跨到邻格里互相穿过，但不焊在一起。
- **上下交替**：编织的压/沉要么做进一块里（2×2 周期，`weave_plain`、`weave_basket`、`wire_square`：边上都在半高处），要么一块只有一个交叉、靠 RotateAlternate 隔块转 90°（`woven`）。
- **封口**：笼子的开放边（平面网格的四周）上，单元的截面按“边上的开放边连成环、到角柱上的端点沿角柱接起来”封成面，结果仍然闭合。
- **焊接后整体光滑**：所有块先焊成一个网格，再整体 Catmull–Clark（Level 次；开放边和三个以上面共用的边当折边）。接缝在光滑前就已经是同一组点，光滑后看不出来。Output=SubD 时焊好的网格直接当细分的控制网格。
- **三角面和 n 边形**：Triangles=Yes 时三角面把单元 v=1 一边收到一个点（会挤扁，接缝仍对得上）；SplitQuads=Yes 把所有面先按中心切成四边面，最干净。

面数是单元本身（光滑前）；“4×4 平面 / L2”是 4×4 网格上焊好、封口后的面数和 Level=2 光滑后的面数。检查：4×4 平面网格和 60 个四边面的球形笼子（二十面体的三角面各切成 3 个四边面，点周围有 3、4、5 个面）上，焊接后的开放边、非流形边、重复面（`tileMeshCheck`）。

| 名字 | 标题 | 类别 | 类型 | 面数 | 4×4 平面 / L2 | 平面 | 球形笼子 |
|---|---|---|---|---|---|---|---|
| `weave_plain` | Plain Weave 平纹编织 | Weave | any | 384 | 6272 / 99840 | 闭合 | 闭合 |
| `weave_basket` | Basket Weave 篮纹编织 | Weave | any | 512 | 8320 / 132608 | 闭合 | 闭合 |
| `weave_twill` | Twill 斜纹 | Weave | grid | 640 | 10368 / 165376 | 闭合 | 走向断开处开口 |
| `woven` | Woven Strip 编织带 | Weave | any（配 RotateAlternate） | 256 | 4192 / 66688 | 闭合 | 闭合 |
| `knit_stockinette` | Stockinette Knit 平针针织 | Knit | grid | 200 | 3216 / 51392 | 闭合 | 走向断开处开口 |
| `chainmail_4in1` | Chain Mail 4-in-1 四合一链甲 | Chain | standalone | 320 | 5120 / 81920 | 闭合（每环一件） | 闭合 |
| `chain_link` | Chain Link 铁丝网 | Chain | grid | 256 | 4128 / 65920 | 闭合 | 走向断开处开口 |
| `chainmail` | Chain-Mail Ring 链甲环 | Chain | standalone | 64 | 1024 / 16384 | 闭合 | 闭合 |
| `lattice_cubic` | Cubic Lattice 立方格构 | Lattice | any | 50 | 832 / 13184 | 闭合，一件 | 闭合，一件 |
| `lattice_bcc` | Body-Centred Lattice 体心格构 | Lattice | any | 670 | 10848 / 173056 | 闭合，一件 | 闭合，一件 |
| `lattice_pyramid` | Pyramid Truss 四角锥桁架 | Lattice | any | 130 | 2112 / 33664 | 闭合，一件 | 闭合，一件 |
| `lattice_octet` | Octet Truss 八面体桁架 | Lattice | any | 298 | 4800 / 76672 | 闭合，一件 | 闭合，一件 |
| `lattice_diamond` | Diamond Lattice 金刚石格构 | Lattice | grid | 130 | 2112 / 33664 | 闭合 | 走向断开处开口 |
| `lattice_minimal` | Minimal Surface Cell 极小曲面单元 | Lattice | any | 50 | 832 / 13184 | 闭合，一件 | 闭合，一件 |
| `perf_round` | Round Holes 圆孔板 | Perforated | any | 84 | 1440 / 22656 | 闭合，一件 | 闭合，一件 |
| `perf_staggered` | Staggered Holes 错位圆孔板 | Perforated | any | 152 | 2496 / 39680 | 闭合，一件 | 闭合，一件 |
| `perf_hex` | Hex Holes 六角孔板 | Perforated | any | 84 | 1440 / 22656 | 闭合，一件 | 闭合，一件 |
| `perf_slot` | Slot Holes 长圆孔板 | Perforated | any | 84 | 1440 / 22656 | 闭合，一件 | 闭合，一件 |
| `perf_cross` | Cross Holes 十字孔板 | Perforated | any | 84 | 1440 / 22656 | 闭合，一件 | 闭合，一件 |
| `frame` | Hollow Frame 空心框 | Perforated | any | 84 | 1440 / 22656 | 闭合，一件 | 闭合，一件 |
| `honeycomb` | Honeycomb 蜂窝 | Perforated | grid | 92 | 1504 / 23936 | 闭合，一件 | 走向断开处开口 |
| `scales_fish` | Fish Scales 鱼鳞 | Scales | standalone | 106 | 1696 / 27136 | 闭合 | 闭合 |
| `scales_shingle` | Shingles 瓦片 | Scales | standalone | 106 | 1696 / 27136 | 闭合 | 闭合 |
| `quilt_pillow` | Pillow Quilt 枕形绗缝 | Quilting | any | 128 | 2304 / 35840 | 闭合，一件 | 闭合（内外两层壳） |
| `quilt_tufted` | Tufted 拉扣软包 | Quilting | any | 128 | 2304 / 35840 | 闭合，一件 | 闭合（两层壳） |
| `quilt_bumps` | Quilted Bumps 小鼓包绗缝 | Quilting | any | 128 | 2304 / 35840 | 闭合，一件 | 闭合（两层壳） |
| `quilt_channel` | Channel Quilt 条形绗缝 | Quilting | grid | 128 | 2304 / 35840 | 闭合，一件 | 走向断开处开口 |
| `armour_plate` | Riveted Plate 铆钉板 | Armour | any | 288 | 4992 / 78336 | 闭合，一件 | 闭合（两层壳） |
| `armour_tread` | Tread Plate 花纹钢板 | Armour | any | 288 | 4992 / 78336 | 闭合，一件 | 闭合（两层壳） |
| `rope` | Rope 绳 | Cable | grid | 288 | 4656 / 74304 | 闭合 | 走向断开处开口 |
| `cable_twist` | Twisted Cable 双股绞线 | Cable | grid | 192 | 3104 / 49536 | 闭合 | 走向断开处开口 |
| `wire_square` | Square Wire Mesh 方孔编织网 | Wire Mesh | any | 256 | 4160 / 66304 | 闭合 | 闭合 |
| `wire_expanded` | Expanded Mesh 钢板网 | Wire Mesh | grid | 240 | 3936 / 62592 | 闭合，一件 | 走向断开处开口 |
| `truchet_arcs` | Truchet Arcs 特鲁谢弧线 | Truchet | any（配 RandomRotate） | 80 | 1312 / 20864 | 闭合 | 闭合 |
| `egg_crate` | Egg Crate 蛋托 | Relief | any | 128 | 2304 / 35840 | 闭合，一件 | 闭合（两层壳） |
| `waffle` | Waffle 华夫格 | Relief | any | 128 | 2304 / 35840 | 闭合，一件 | 闭合（两层壳） |
| `knurl` | Knurl 滚花 | Relief | any | 128 | 2304 / 35840 | 闭合，一件 | 闭合（两层壳） |
| `pyramid` | Pyramid 四棱锥 | Relief | any | 32 | 640 / 9728 | 闭合，一件 | 闭合（两层壳） |
| `wavefin` | Wave Fin 波浪肋 | Relief | grid | 64 | 1040 / 16576 | 闭合 | 走向断开处开口 |
| `stud` | Stud 圆钉 | Standalone | standalone | 38 | 608 / 9728 | 闭合 | 闭合 |
| `brace` | Cross Brace 交叉撑 | Standalone | standalone | 54 | 864 / 13824 | 闭合 | 闭合 |
| `knot` | Knot 结 | Standalone | standalone | 192 | 3072 / 49152 | 闭合 | 闭合 |

允许的例外：编织、绳、链甲的每根线 / 每个环是各自的一件（“件数”不是 1）；板类在球上是内外两层闭合的壳（板本来就是夹层）；`grid` 单元在球形笼子上走向断开处开口（Align 在球上做不到处处同向，这是它们的限制）。没有一个单元有非流形边或重复面。原来的 10 个名字都还能用：`woven`、`frame`、`honeycomb`、`pyramid`、`wavefin` 改成无缝的；`chainmail`、`stud`、`brace`、`knot` 归到独立件（`brace` 现在是一个中心节点带四根臂）；`lattice`（角上的散杆，接不起来）不再列在库里，这个名字现在给出 `lattice_bcc`。

- `truchet_arcs`：两段四分之一圆弧都从边的中点（截面）出发到相邻边的中点，随机转向后仍然连成连续的曲线或闭环，只在网格的外边断开；预览用 5×5 的网格，看得出曲线走向。
- `knit_stockinette`：一行线圈，一个面一针。纱从两针之间的沉降弧沿左腿爬上去，在上一个面里绕成针头弧，再从右腿下来；两条腿从后到前穿过下面那一行的针头（它横在本面的下部），所以上下两行互相套住，沿 u 一路连续。曲线是过 10 个控制点的周期 Catmull–Rom。
- `chainmail_4in1`：欧式四合一。一个面四个环两行，同一行的环朝一边倒（像倒下的一排硬币），下一行朝另一边；每个环穿过上一行两个、下一行两个（包括跨到邻面的）。设计时算过：和这四个环的环绕数是 ±1，和其他环是 0；环的中心线之间最近 0.135 个面宽。
- `wire_expanded`：钢板网。一张薄板冲出长菱形孔（沿 u 是横向的两倍），一个面两行（每行中间一个整孔，x 两侧各半个），两行在 y = 0.5 处焊成一张；网条朝同一边扭转。现在是 grid 类。

**线、环之间的间隙**（`tileClearance`，`dnurbs_tile_previews --clearance`）：单元铺在 4×4 平面网格上（Thickness 1、Level 2），分开的线 / 环 / 行之间，一件的点离另一件曲面最近多远（单位是面宽；点落到另一件里面算负数，就是穿插了）。测试 `tile_strand_clearance` 要求都大于 0.005：

| 单元 | 件数 | 最小间隙 |
|---|---|---|
| `weave_plain` | 16 | 0.055 |
| `weave_basket` | 32 | 0.041 |
| `weave_twill` | 32 | 0.020 |
| `woven` | 8 | > 0.12 |
| `wire_square` | 16 | > 0.12 |
| `knit_stockinette` | 4 | 0.025 |
| `chainmail_4in1` | 64 | 0.030 |
| `chain_link` | 8 | > 0.12 |
| `chainmail` | 16 | > 0.12 |
| `rope` | 12 | 0.064 |
| `cable_twist` | 8 | 0.043 |
| `truchet_arcs` | 8 | > 0.12 |

这只看不同件之间；同一根线自己贴近自己（比如针织的针头弧和自己的腿）没有查。

### 自己做单元

1. 在 0..1 × 0..1 × 0..1 的盒子里建一个四边面网格（z 是厚度方向）。要接到邻块的地方**开口**，开口的点正好落在盒子侧面上（x=0、x=1、y=0 或 y=1）；不要在侧面上放封口面。
2. 相对两侧的开口要一样：x=0 上点 (y, z) 对应 x=1 上点 (y, z)，y=0 和 y=1 同理。想在任何笼子上都能接，四个侧面的开口要一样，而且关于边的中点左右对称。
3. 盒子里面不要有别的开放边（洞），也不要有三个面共用的边。
4. 低面数就够：结果会整体光滑，四边的管子光滑后就是圆管。
5. 选中它运行 SaveTile：已经在盒子里的网格原样保存（不再缩放），否则按包围盒缩进盒子。保存后提示它属于哪一类，对不上时说哪一侧和哪一侧对不上（比如“x = 0 一侧和 x = 1 一侧对不上”），盒子里有几条开放边。

### 节点（节点编辑器“SubD”类，16 种）

| 节点 | 输入 → 输出 |
|---|---|
| Deconstruct SubD | SubD → Vertices、Edges（线）、Edge Start/End（点号）、Creased、Faces（点号列表文字 "0,1,2,3"）、Centers、Normals、Areas |
| Construct SubD | Vertices（整表）、Faces（整表，点号列表文字）、Creases（边号，可空）→ SubD |
| Mesh to SubD / SubD to Mesh | 网格 ↔ 细分（Creases 保留锐边；Smooth+Level 或控制网格） |
| SubD Faces by Index / by Normal / by Area | 按序号（负数从后数）、按法线方向和角度、按面积挑面 → 面号 |
| SubD Parts in Box | 两个角点的盒子里的点、两端都在里面的边、所有角都在里面的面 |
| Move SubD Vertices | 点号（整表）+ 位移（一个给全部，或一个点一个）→ 新 SubD |
| Set SubD Creases | 边号（整表）+ Crease → 新 SubD |
| Extrude SubD Faces | 面号（空：全部）、Distance、Individual → 新 SubD、Top Faces、Side Faces |
| Inset SubD Faces | 面号（空：全部）、Fraction → 新 SubD、Inner Faces、Ring Faces |
| Delete SubD Faces / Subdivide SubD | 删面；细分 Level 次（成为控制网格） |
| Tile Unit | 名字 → 单元网格（Unit）、所有单元的名字 |
| Tile Faces | Geometry（细分或网格）、Unit 和 TileFaces 的选项（末尾加了 Level=2、Random Rotate、Seed）→ Tiles、Count |

点号、边号、面号的规则：点 i 是细分的第 i 个控制点（按顶点 id 排），面 j 是第 j 个面，边 k 是按两端点号排序后的第 k 条边——Deconstruct SubD 给出的就是这些号。每个节点都在细分的一份拷贝上算，不改文档；烘焙（Bake）时才加进模型。
