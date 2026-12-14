# 作图步骤图（花窗格和规则几何的地基）

> 内部 ID：`curve.tracery_graph`
> 命令：`TraceryGraph`、`Tracery`

## 多解：用规则选，不用“第几个解”

两圆相交有两个点，和三个圆相切的圆最多八个。步骤后面跟**规则**，按顺序作用：

- **筛选**（留下满足的）：`left:L` / `right:L`（在有向直线 L 的左 / 右侧，点或圆心）；`in:F`（在圆 F 里面，相切圆就是内切）、`out:F`（在外面，外切）、`around:F`（把 F 包在里面）；`inside:C`、`outside:C` 同 `in`、`out`。
- **择优**（留下最好的，并列的都留）：`near:X`、`far:X`（离点 X 最近 / 最远）；`small`、`large`（半径最小 / 最大）；`left`、`right`、`up`、`down`（平面里 x 最小 / 最大、y 最大 / 最小）。

## 存储、撤销

- 图的文字和这些对象的改动在**同一个撤销步**里，撤销 / 重做一起走。
- `TraceryGraph` 一次运行是一个撤销步；`run_code` 一次运行是一个撤销步。

## TraceryGraph 命令

```
TraceryGraph
  new Rose trefoil        # 空图：new Rose；例子：trefoil、foils、pointed
  set R 120               # 改根
  F2 = offset F -3        # 加一步或改一步（同名就替换）
  inner: circle F2        # 加一个成品
  remove F2               # 去掉一步，连同用到它的
  list                    # 每一步的状态
  text                    # 整张图的文本
  Enter
```

只有一张图时自动打开它；`use 名称` 换一张，`delete 名称` 连曲线一起删。在一行里给多个输入时每个输入加引号：`TraceryGraph "new Rose trefoil" "set R 120" Enter`。

## 脚本（run_code）

```js
dn.tracery.set('Rose', {example: 'trefoil'});   // 或者整张图的文本
dn.tracery.root('Rose', 'n', 5);
dn.tracery.line('Rose', 'G = offset F -4');
const g = dn.tracery.get('Rose');   // ok, first_failure, items[{name, line, status, why, value, choice, ambiguous, stale}], products[{curves}], objects[{id, key}], text, graph
dn.tracery.svg('Rose');             // 作图图（SVG 文本）
dn.tracery.list(); dn.tracery.ops(); dn.tracery.remove('Rose', 'G'); dn.tracery.delete('Rose');
```

`get` 的 `value`：数 `{n}`、点 `{p:[x,y]}`、线 `{l:[x,y,dx,dy]}`、圆 `{c:[x,y,r]}`（平面坐标）。

## 例子：三叶饰

```
n = number 3
R = number 100
w = number 6
O = point 0 0
Outer = circle O R
A = polar O R 90
Axis = line O A
M1 = rotate Axis O -180/n        # 叶和叶之间的分隔线
M2 = rotate Axis O 180/n
F = tangent Outer M1 M2 in:Outer near:A
Fs = array F O n
T = touch Fs.0 Fs.1
T' = mirror T Axis
outer: circle Outer offsets -w/2,w/2 nocentre
foil: arc Fs.0 from T' to T long array O n offsets -w/2,w/2
```

F 的半径就是 r = R·sin(π/n)/(1+sin(π/n))（测试核对到 1e-9），n 改成 4–8 仍然成立。

## 母题、`Tracery` 命令和修剪好的窗棂（47C）

### 14.1 母题就是一段步骤

每个母题都由 47A 的步骤写成，参数是根，所以 `TraceryGraph use 名称` 打开后可以逐步看、逐步改。母题放在一个“场圆”里（`O` 圆心、`R` 半径、`Outer` 圆）：

| 母题 | 作法 | 要点 |
|---|---|---|
| `foils` 叶饰圈（3–8 叶） | 两条分隔线 `M1`、`M2`（轴线转 ±180°/n），`F = tangent Outer M1 M2 in:Outer near:Top`，阵列 | r = R·sin(π/n)/(1+sin(π/n))；**尖角关**：每片叶是整圆（叶眼、中间、靠外圈的三角各成一个开口）；**尖角开**：叶眼 `E` 和外圈内沿（R − w/2）、两条分隔线相切，中心线 `L = offset E w/2`，相邻两叶中心线靠外的交点 `Y` 是尖角的根，成品是 `Y'` 到 `Y` 的优弧：修剪后叶眼两两相切，尖角收成一个尖点 |
| `petals` 旋转花瓣 | `C = circle Cp P`：过圆心、在顶点 `P` 内切外圈的半圆，n 个同向旋转 | Pl. XIII 那种转动的玫瑰 |
| `mouchettes` 鱼泡 | 同样的半圆，从中心圆（hub，半径 q·R）外切点到外圈内切点 | n = 2、q = 0：两枚对转（Tab. 9 那种 S 形分开的一对）；n ≥ 3、q > 0：绕中心旋转的一圈（Tab. 19 那种）。只做这两种，不追求通用。**尖角开**（77L）：每个鱼泡的圆头就是脊线那半圆补成的整圆 `C`，里面再作一个三叶（`HE` 和脊线条内沿、两条 ±60° 分隔线相切，中心线外移 w/2），三叶相接处收成尖角；两个圆头之间不足一条窗棂宽，或叶眼半径小于 1.5 倍窗棂宽时不画尖角 |
| `star` / `polygon` | 圆上 n 等分点，连第 k 个：`segment Vs.0 Vs.k array O n` | 星形 {n/2}（五角星、六角星），n < 5 时和多边形一样 {n/1}（三角、四方） |
| `fill` 递归填充 | 先 n 片叶和中心圆，再在每个空隙里作和三边都相切的圆（`tangent A B C`，`near:` 三个切点的重心），新空隙按同样规则再填 | `levels` 层（0–4）；空隙里的圆只写第一个扇区，成品按 n 阵列 |
| `none` | 只有外框 | |

外框：

- `circle`：外框就是场圆。
- `rectangle`：宽 `S`、高 `H`（0 是正方形），场圆是内切圆（正方形时四边都切）。
- `arch`：尖拱，等边 / 锐尖 / 钝尖（弧半径 = 跨度 × 1、1.5、0.75，圆心在起拱线上），下面有竖直的边框（`J`，0 时是一条底边）。`lights 2`：拱里两个同型的小尖拱（各半跨，外侧弧在起拱点和大拱内切），中间竖棂；小拱上面的圆窗 `Outer = tangent CW LE RW in:CW out:LE out:RW up`（在大拱里、外切两个小拱），场圆就是它，母题画在圆窗里。`lights 0`：拱头里和两段弧、起拱线相切的圆。

根（全部都是 `number`，所以只看图就知道是什么设计）：`frame`（0 圆、1 尖拱、2 方框）、`motif`（0 foils … 6 none）、`n`、`S`（圆的半径 / 拱的跨度 / 方框的宽）、`H`、`J`、`arch`、`k`（弧半径 / 跨度）、`lights`、`w`（窗棂宽）、`layers`（线脚层数）、`cusps`、`depth`（挤出深度，0 平面）、`levels`、`q`（中心圆 / R）。

名字以 `c_` 开头的成品是作图线（放到作图线图层），其余是窗棂的中心线（骨架）。

### 14.2 窗棂怎么修剪

47A 的窗棂是同心偏移，交接处会交叉。47C 从中心线算出窗棂区域，全部是精确的圆弧和直线：

1. 把所有中心线（弧、整圆、线段）在每个交点和切点处切开，做平面排列：相切的两圆只交一点；从同一点同方向出发的曲线，按曲率区分先后（弯得更多的更靠逆时针）。描出每个面。
2. 每个有界的面是一个开口：它的边界向里移半个窗棂宽，弧换成同心圆、线段平行移动，相邻两条在交点处接上（经典的花窗格斜接：叶和外圈交成尖角，尖角开时两个叶眼相切处收成尖点）；交点选在这个角的里面、离角点最近的那个；被移没了的边去掉，邻边直接相接；两条移动后不相交（中心线在面里断头）时用半径 w/2 的圆头接上；整个开口被移没了（比窗棂还小）就不开，计入 `vanished`。
3. 外面那个面的边界向外移半个窗棂宽，就是外框的外沿。

窗棂 = 外框外沿 − 所有开口：一个平面区域（可以带岛），挤出后是闭合实体。线脚层数 L：开口边界分别移 w/2、w/2 − a、…（a = w/(2L)），外框外沿不动；挤出时最宽的一层最矮、最窄的芯最高（每层高 depth·(k+1)/L），各层的竖面、台阶面和顶面拼成一个闭合实体。平面时每一层台阶是一个面。

### 14.3 `Tracery` 命令

```
Tracery Frame=Circle Motif=Foils Count=4 Size=100 BarWidth=6 Layers=1 Cusps=No Depth=0 0,0,0
Tracery Example=Window 0,0,0
```

- 选项：`Frame`（Circle / Arch / Rectangle）、`Motif`（Foils / Petals / Mouchettes / Star / Polygon / Fill / None）、`Count`、`Size`、`BarWidth`、`Layers`、`Cusps`、`Depth`；尖拱时还有 `Arch`（Equilateral / Lancet / Drop）、`Lights`（0 或 2）、`Jambs`；方框时 `Height`（Square 是正方形）；`Fill` 时 `Levels`；`Mouchettes` 时 `Hub`；`Example` 一次给出一个例子的全部选项。选项在程序运行期间记住。
- 然后点中心（或输入点，Enter 放在原点）。设计放在当前工作平面上。
- 输出分三个图层（`Tracery` 的子图层）：`Construction`（作图线，虚线）、`Skeleton`（窗棂中心线）、`Bars`（窗棂：平面区域，或 `Depth` > 0 时的闭合实体）。
- 每个设计是一张步骤图，名字 `Tracery1`、`Tracery2`……；`TraceryGraph` 里 `use Tracery1` 之后 `set n 6`、改某一步，结束时窗棂跟着重做（撤销步结束时的钩子做，不会被建构历史当成“自己改了”）。
- **历史**：打开记录历史（`History Record=Yes` 或状态栏按钮）时，窗棂带 `Tracery` 的历史记录，值就是选项（`frame motif count size height jambs arch lights bar layers cusps depth levels hub`）。`set_history_value`（或 `get_object` 的 `made_by`）改一个值：窗棂按新值重做，同一步结束时图的根跟上；改的是结构（`frame`、`motif`、`cusps`、`lights`、`levels`，或星形的步数）时整段步骤重写。反过来用 `TraceryGraph` 改根，历史记录里的值也跟上。

### 14.4 例子（按规则自己重画）

| 名字 | 内容 |
|---|---|
| `circles6` | 圆里六个半径 R/3 的圆，和外圈、彼此都相切（Tab. 13 左上那种） |
| `rosette` | 十二个同向旋转的半圆花瓣（Pl. XIII 那种） |
| `window` | 等边尖拱，两个小尖拱，上面圆窗里一个带尖角的四叶饰（Pl. XX 那种几何窗） |
| `mouchettes2` | 圆里一对对转的鱼泡，圆头里带尖角三叶（Tab. 9 那种） |
| `whirl3` | 绕中心圆旋转的三个鱼泡，圆头里带尖角三叶（Tab. 19 那种） |
| `star5` | 圆里的五角星 |
| `fill` | 三叶饰，空隙填两层相切圆 |
| `panel` | 正方形镶板里带尖角的四叶饰 |

命令：`Tracery Example=名字`；脚本：`dn.tracery.design({example: 'window'})`。

### 14.5 脚本（run_code）

```js
dn.tracery.motifs();                              // 外框、母题、拱形、例子（带各自的选项）、默认值、已有的设计
const x = dn.tracery.motif({motif: 'foils', count: 5, cusps: true});   // 展开，不加进模型：text、每一步、bars.openings
const r = dn.tracery.design({example: 'window', at: [0, 0, 0]}, 'W');  // 加进模型，和 Tracery 命令一样
dn.tracery.root('W', 'w', 5);                     // 改根：曲线和窗棂一起重做
dn.tracery.get('W');                              // 47A 的回答，再加 bars（窗棂对象 id）和 spec（选项）
dn.tracery.svg('W');                              // 作图图加上填色的窗棂
dn.tracery.delete('W');                           // 图、曲线和窗棂一起删
```

spec 的字段：`example`（先取例子，再用其余字段覆盖）、`frame`、`motif`、`count`、`size`、`height`、`jambs`、`arch`、`lights`、`bar`、`layers`、`cusps`、`depth`、`levels`、`hub`，`design` 另外有 `at`。

### 14.6 给 47D / 47E

- 窗棂区域在 `trimBars`（`TraceryBars.h`）：输入任意中心线（`ProductCurve`），输出外沿和每层开口的闭合环（精确弧和线段）。47D 截取、47E 台阶线脚和截面扫掠都可以直接用这些环；`loopCurve` 转成 3D 曲线，`barsBrep` 出平面或台阶实体。
- 开口边界离中心线正好 w/2，47E 的 SDF 做法可以直接用中心线做距离场，结果和这里一致。
- 现在线脚是“台阶”（每层同宽），截面库（48A）来了以后换成截面扫掠。
- 设计的选项都在图的根里；`specOf(graph)` 读回；结构键 `structureKey` 决定步骤是否要重写。
