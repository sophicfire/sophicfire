# 节点参数化建模（NodeEditor；第一步：核心和编辑器；第二步：NodePlayer、帮助、节点包、脚本节点）

> 内部 ID：`tools.grasshopper`、`tools.grasshopper_player`、`tools.grasshopper_plugin_list`、`view.grasshopper_help`
> 命令：`NodeEditor`、`NodePlayer`、`NodePluginList`、`NodeEditorHelp`
> 入口：Tools 菜单；命令行

## 流程

```text
NodeEditor          打开节点编辑器窗口（单独的窗口，可以和模型窗口并排；再执行一次把它提到前面）
  上方工具条        搜索框（输入英文或中文名，回车或双击加一个节点到画布中间）、
                    撤销 / 重做（只管图，不动模型）、Bake、预览开关、停止计算、进度条、
                    打开 / 另存为（.dnnodes）
  画布              节点：圆角方块，左边输入、右边输出，顶上一条按类别着色的色条和节点名
                    连线：从输出点拖到输入点；一个输入只接一条线（新线替换旧线），一个输出可以接很多条
                    断开：从输入点把线拖走放开；或者右键线 → 断开；或者选中线按 Delete
                    选：点节点；框选（从空白处拖）；Shift 加选；Delete 删选中的节点
                    移动：拖节点（多选一起拖）
                    缩放：滚轮；平移：中键拖、右键拖，或按住空格拖；Esc 取消选择
                    注释框（就是分组）：选几个节点按 Cmd+G（或右键 → 注释框…）：填标题、说明文字、颜色、标题字号；
                          节点后面一个带颜色的框，顶上标题和说明；拖框头移动框里所有节点；双击框头改；
                          右键框 → 编辑 / 颜色 / 选中框里的节点 / 去掉框
                    加节点：Tab 或轻按一下空格（按住空格是平移），或双击空白处：鼠标那里浮出一个搜索框，
                          打字（英文、中文）、上下键选、回车加在那里；Esc 关掉
                    从端口拖线放在空白处：浮出同样的搜索框，只列有合适端口的节点（按类型和能换的规矩，
                          见“数据”），选一个就加在那里并接上它第一个合适的端口（加节点和接线是一步撤销）；
                          从输入点把已接的线拖走放开仍然只是断开，不弹搜索框
                    复制 Cmd+C、剪切 Cmd+X、粘贴 Cmd+V（粘在鼠标那里）、复制一份 Cmd+D：带着选中节点之间的线、
                          值和整个在里面的注释框；剪贴板里是图的文字（dnurbs-nodes），可以粘到另一个窗口、另一个文件；
                          每个都是一步撤销
                    转折点：双击一条线（或按住 Option 点它）在那里加一个小圆点，线从它穿过，拖它把线弯过去；
                          它原样传数据，可以从它再拉出多条线
                    排列（右键 → 排列，或按键）：左对齐 Cmd+Option+←、右 →、上 ↑、下 ↓；横向均分 Cmd+Option+H、
                          竖向均分 Cmd+Option+V；L 整理：按数据流从左到右分列（上游在左，经过转折点也算），
                          列里按上游的位置排；没选节点时 L 整理全部；每个一步撤销
                    对齐网格：工具条“对齐网格”开关（或右键菜单），开着时拖动的节点落在点阵上（每 24 一格），
                          点阵颜色变深；记住开关
                    折叠：双击节点标题条（或点标题条上的小三角、右键 → 折叠）只剩标题条，所有输入叠在左端、
                          输出叠在右端；往折叠的节点上接线，接到第一个合适的（输入优先没接线的）；再双击展开
                    停用（Bypass）：选中按 B（或右键 → 停用）：节点不算，每个输出拿第一个类型相合的输入原样传过去
                          （没有就空）；画成半透明加斜纹，底行写“已停用”；再按 B 恢复
                    鼠标停在线上：提示数据的类型、项数、前几项，从哪个节点到哪个节点；停在端口上：它的类型、
                          要整个列表还是逐项、接自哪里、现在的值
                    线按数据类型着色（数蓝、整数青、开关红、文字黄、点紫、向量粉、平面靛、几何绿、任意灰），
                          选中节点的线加粗加亮；工具条“按键”：颜色图例和画布上的所有按键
                    小地图：画布右下角，整张图缩小，橙框是现在看到的部分，点或拖到哪里看哪里；M 或工具条开关
                    F 看选中的节点（没选就看全部），Shift+F 看全部，Home 缩放回 1:1
  节点上            数字、滑块、整数、开关、文字节点在节点上直接显示值；滑块可以在节点上拖；
                    出错：节点边框变红，下面一行写原因；警告：橙色
                    右下角小字：算了多少毫秒、多少项结果
  右侧面板          选中一个节点：列出它的每个输入，没接线的可以改（数、点 "x,y,z"、开关、文字……）；
                    接了线的显示“来自 …”；下面是输出的值、出错和警告；
                    “从模型拾取”节点：按钮“用模型里选中的物体”
  视口              所有打开了预览的节点，结果画在模型视口里（青绿色，不是模型里的物体，不能选、不进文件）；
                    选中的节点的结果画成橙色
  Bake              把选中节点（没选就是所有打开预览的节点）的几何结果放进模型，成为普通物体，
                    在当前图层，一次 Bake 一步撤销，放完选中它们
```

### 节点

| 类别 | 节点 | 输入 → 输出 |
|---|---|---|
| 参数 | Number 数字 | Value → Value |
| | Slider 滑块 | Min、Max、Value（拖动时夹在 Min 和 Max 之间）→ Value |
| | Integer 整数 | Value → Value |
| | Boolean 开关 | Value → Value |
| | Text 文字 | Value → Value |
| 向量 | Point 点 | X、Y、Z → Point |
| | Vector 向量 | X、Y、Z → Vector |
| | Plane 平面 | Origin、X Axis、Y Axis → Plane |
| 列表 | List 列表 | A–F（没接的跳过）→ List（按顺序接起来） |
| | List Item 列表项 | List（整个列表）、Index（超出就从头绕回，负数从尾数）→ Item |
| | List Length 列表长度 | List（整个列表）→ Length |
| | Range 范围 | Start、End、Count → Range（Count 个数，两端都含） |
| | Series 数列 | Start、Step、Count → Series |
| 数学 | Expression 表达式 | Expression（文字）、x、y、z、a、b → Result |
| 模型 | Pick from Model 从模型拾取 | （存着模型里物体的 ID）→ Geometry |
| 命令 | 每个能离线跑的 Sophicfire 命令一个节点，按注册表 ID | 见第 4 节第 1–3 条 |

| 类别 | 节点（英文名 中文名：输入 → 输出） |
|---|---|
| 数学 | Addition 加法、Subtraction 减法、Multiplication 乘法、Division 除法（除以零出错）、Modulus 取余（符号跟 B）、Power 乘方：A、B → Result；Negative 取负、Absolute 绝对值、Square Root 平方根、Logarithm 对数（自然对数）：Value → Result；Round 取整：Value、Decimals → Nearest、Floor、Ceiling；Minimum、Maximum：A、B → Result；Clamp 夹紧：Value、Min、Max → Result |
| | Sine、Cosine、Tangent of Angle（正弦、余弦、正切，弧度）、Arcsine、Arccosine：Value → Result；Arctangent：Y、X → Result；Degrees（弧度→度）、Radians（度→弧度）；Pi、Euler Number、Golden Ratio：Factor → Result（常数乘倍数） |
| | Domain 定义域：A、B → Start、End、Length、Middle（没有区间这种值，定义域就是两个数）；Domain Value：Start、End、Parameter（0–1）→ Value；Remap 重映射：Value、Source Start/End、Target Start/End → Result；Bounds：Numbers（整个列表）→ Start、End；Sum、Average、Product：Numbers（整个列表）→ 和、平均、积 |
| | Random 随机数：Start、End、Count、Seed → Numbers（同一个 Seed 在哪台机器上都出同样的数）；Compare 比较：A、B → Equal、Smaller、Larger |
| 向量 | Deconstruct Point 拆解点：Point → X、Y、Z；Vector from Points：Start、End → Vector、Length；Vector Sum、Vector Difference：A、B → Vector；Scale Vector：Vector、Factor；Vector Length：Vector → Length；Set Length：Vector、Length；Unit Vector；Reverse Vector；Dot Product → Dot；Cross Product → Cross；Angle Between：A、B → Angle（弧度）、Degrees |
| | Distance：A、B（点）→ Distance；Mid Point：A、B → Point；Average Point：Points（整个列表）→ Point；Closest Point：Point、Points（整个列表）→ Point、Index、Distance；Unit X、Unit Y、Unit Z：Factor → Vector；XY Plane、XZ Plane、YZ Plane：Origin → Plane；Plane from Normal：Origin、Normal → Plane；Deconstruct Plane：Plane → Origin、X Axis、Y Axis、Z Axis |
| 列表 | Sort List：Keys、Values（可空；都是整个列表）→ Keys、Values、Indices（数在前按大小，其余按文字）；Reverse List；Shift List：List、Shift、Wrap；Sub List：List、Start、End（索引，两端都含）→ List、Indices；First and Last → First、Last |
| | Cull Pattern：List、Pattern（开关，循环用）→ List（为是的留下）；Cull Index：List、Indices、Wrap；Dispatch：List、Pattern → A（为是）、B；Pick by Pattern：Pattern、If Yes、If No（都是整个列表）→ List；Weave：Pattern（0–3）、A–D → List |
| | Repeat List：List、Length；Duplicate List：List、Times、Keep Order（是：ABCABC，否：AABBCC）；Cross Reference：A、B、Mode（Holistic 两两全配 / Longest / Shortest）→ A、B；Insert Items：List、Items、Index；Replace Items：List、Items、Indices |
| | Partition List：List、Size、Part → List（第 Part 段）、Parts（共几段）——没有数据树，要几段就给 Part 一个 Series；Split List：List、Index（负数从尾数）→ A、B；Find Item：List、Item → Index（没有 -1）、Found；Unique Items → List、Indices；Shuffle List：List、Seed；Remove Empty：List、Blank Text → List、Removed；Fill Gaps：List、Fill（可空：用前一项补）→ List |
| 文字 | Concatenate：A、B → Result；Join Text：Texts（整个列表）、Separator；Format：Format（`{0}`–`{3}`，`{0:2}` 两位小数，`{{` `}}` 是括号本身）、A–D → Text；Split Text：Text、Separator → Parts；Text Length（按字符，不按字节）；Number to Text：Number、Decimals；Text Contains：Text、Search、Match Case → Found、Index；Replace Text：Text、Find、Replace With → Result、Count；Text Case → Upper、Lower |
| 逻辑 | And、Or、Exclusive Or：A、B → Result；Not：Value → Result；Equality：A、B（任意值）→ Equal、Not Equal；Gate：Switch、If Yes、If No → Result（逐项）；Choose：Index、A–D → Result（逐项）；Choose List：Index、A–D（整个列表）→ Result；Route List：Index、List → A–D（整个列表从选中的输出出去） |
| 曲线 | Line：Start、End；Line from Direction：Start、Direction、Length；Polyline：Points（整个列表）、Closed；Curve through Points：Points、Degree（1 或 3）、Closed（用 InterpCrv 的核心）；Circle on Plane：Plane、Radius |
| | Divide Curve：Curve、Count；Divide by Length：Curve、Length → Points、Tangents、Parameters（用 Divide 命令的核心，封闭曲线接缝处只出一次）；Evaluate Curve：Curve、Parameter → Point、Tangent；Point along Curve：Curve、Length、Normalized（是：0–1 按比例）→ Point、Tangent、Parameter |
| | Curve Length；End Points → Start、End；Closest Point on Curve：Point、Curve → Point、Parameter、Distance；Curve Domain → Start、End；Reparameterize：Curve、Start、End；Flip Curve；Offset Curve：Curve、Distance（正数向左）、Plane、Round Corners → Curves（用 Offset 命令的核心）；Join Curves：Curves（整个列表）→ Curves；Curve Area → Area、Centroid |
| 曲面 | Plane Surface：Plane、Width、Height（以原点为中心）；Evaluate Surface：Surface、U、V（0–1）→ Point、Normal、Frame；Surface Domain → U Start、U End、V Start、V End；Iso Curve：Surface、Parameter（0–1）、Along V → Curve；Divide Surface：Surface、U Count、V Count → Points、Normals、U、V（(U+1)×(V+1) 个点） |
| | Closest Point on Surface：Point、Surface → Point、U、V、Distance；Area：Geometry（曲面、多重曲面、网格、封闭平面曲线）→ Area、Centroid；Volume：Geometry（封闭的）→ Volume、Centroid（面积、体积用 Measure 的精确积分，和 Area、Volume 命令一样）；Deconstruct Polysurface → Faces、Edges、Vertices；Bounding Box：Geometry → Box、Min、Max、Center（扁平的没有 Box） |
| 变换 | Move：Geometry、Motion；Rotate：Geometry、Angle（度）、Plane；Rotate about Axis：Geometry、Angle、Center、Axis；Scale：Geometry、Center、Factor；Scale Non-Uniform：Geometry、Plane、X、Y、Z；Mirror：Geometry、Plane；Orient：Geometry、From、To；Linear Array：Geometry、Direction、Count；Polar Array：Geometry、Plane、Count、Angle（360：均分一圈，不重叠） |

变换节点的 Geometry 接什么都行：点、向量（只转不移）、平面、几何（复制一份再变，原来的不动）；不等比缩放时圆、圆弧、旋转面会先换成 NURBS。

表达式：`+ - * / % ^`、括号、比较（`< <= > >= == !=`，真为 1）、`and or not`、`if(c, a, b)`；函数 `sin cos tan asin acos atan atan2 sqrt abs min max pow floor ceil round log log10 exp rad deg`；常数 `pi e`；角度用弧度（`rad()` 把度换成弧度）。

### 数据

- 值的种类：数、整数、开关、文字、点、向量、平面、几何（曲线、曲面、多重曲面、网格、点物体……）。能换的自动换：数 ↔ 整数 ↔ 开关 ↔ 文字，点 ↔ 向量，文字 "1,2,3" → 点，点 → 点物体（给几何输入时）。换不了：节点出错，说哪个输入要什么。
  - 树节点（Graft Tree、Path Mapper、Panel……）声明自己要整棵树：只跑一次，拿到每个输入的整棵树，自己定输出的树。
  - **算不出的留空项：** 每次运行给一项的输出，某次运行出错或什么也没给时留一个空项（不再丢掉，后面的列表不错位），节点警告“N 次运行里有 M 次什么也没给”。空项往下传：下游拿到空项的那次不跑，也留空项。
  - **Simplify 简化（S）：** 所有路径开头相同的几段去掉（每个路径至少留一段）。
- **树节点**（节点库里的“树”类）：

  | 节点 | 输入 → 输出 | 做什么 |
  |---|---|---|
  | Graft Tree 嫁接树 | Tree → Tree | 同嫁接修饰 |
  | Simplify Tree 简化树 | Tree → Tree | 同简化修饰 |

### 重算

- 改了一个值、接线或断线：只有这个节点和它下游的节点标为“脏”，只有它们重算；上游节点的结果留在缓存里。
