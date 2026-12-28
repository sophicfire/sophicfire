<!-- Made by tools/tutorial_book/make_books.py --contents: do not edit by hand. -->
# Sophicfire tutorials / Sophicfire 教程

Two books, each in English and Chinese, to read as PDF: [Sophicfire Guide (en)](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Guide-en.pdf), [Sophicfire Nodes (en)](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Nodes-en.pdf), [Sophicfire 教程 (zh)](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Guide-zh.pdf), [Sophicfire 节点教程 (zh)](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Nodes-zh.pdf). The `.md` files here are their sources, in a format of our own, so they do not read well on GitHub. To make the web pages: `python3 tools/tutorial_book/build_book.py --no-pdf` (then open `build/tutorial_book/index.html`); the PDFs, on a Mac: `python3 tools/tutorial_book/make_books.py`.

两本书，中英文各一份，可以直接看 PDF：[Sophicfire 教程 (zh)](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Guide-zh.pdf), [Sophicfire 节点教程 (zh)](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Nodes-zh.pdf), [Sophicfire Guide (en)](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Guide-en.pdf), [Sophicfire Nodes (en)](https://github.com/sophicfire/sophicfire/releases/latest/download/Sophicfire-Nodes-en.pdf)。这里的 `.md` 是源文件，用的是我们自己的格式，在 GitHub 上直接看不太好读。生成网页：`python3 tools/tutorial_book/build_book.py --no-pdf`，然后打开 `build/tutorial_book/index.html`；生成 PDF（Mac 上）：`python3 tools/tutorial_book/make_books.py`。

## Sophicfire Guide

- Foreword: [Sophicfire: 3D modelling infrastructure for AI](en/sophicfire-foreword.md)
  <br><sub>In one sentence · Why a modeller built for AI · How it differs from the modellers on the market · The difference at a glance · What isn&#x27;t good enough yet · Why &quot;infrastructure&quot;</sub>

**Part one · Basics**

- 1. [The interface](en/sophicfire-01-interface.md)
  <br><sub>The window · The command line · Changing what you just made · Tabs, buttons and the sidebar · Panels · The status bar</sub>
- 2. [Views, construction planes and snaps](en/sophicfire-02-views.md)
  <br><sub>Four views · Display modes · Construction planes · Coordinates · Snaps</sub>
- 3. [Selecting and visibility](en/sophicfire-03-select.md)
  <br><sub>Clicking and dragging · Selecting by kind and by history · Getting things out of the way</sub>
- 4. [Curves](en/sophicfire-04-curves.md)
  <br><sub>Drawing curves · Control points or points on the curve · Editing an outline · Fewer points · Curves from objects</sub>
- 5. [Surfaces](en/sophicfire-05-surfaces.md)
  <br><sub>Extrude · Loft · Revolve · Sweep · Network and planar surfaces · Editing surfaces · Is it smooth?</sub>
- 6. [Solids](en/sophicfire-06-solids.md)
  <br><sub>Primitives · Booleans · A bracket · Push, pull and shell</sub>
- 7. [SubD](en/sophicfire-07-subd.md)
  <br><sub>SubD primitives · Pull a face, crease an edge · Cut, inset, bevel · Symmetry · From SubD to NURBS</sub>
- 8. [Meshes](en/sophicfire-08-mesh.md)
  <br><sub>From NURBS to mesh · Lighter and tidier · Mesh Booleans · Open meshes and holes</sub>
- 9. [Transform, array, deform](en/sophicfire-09-transform.md)
  <br><sub>The basic transforms · Arrays · Deforming</sub>
- 10. [Layers, properties, groups and blocks](en/sophicfire-10-layers.md)
  <br><sub>Layers · Properties · Groups · Blocks</sub>
- 11. [Dimensions, annotation and layouts](en/sophicfire-11-drafting.md)
  <br><sub>A plate to draw · Dimensions · Radius, notes and hatches · Flat views of a solid · Layouts</sub>
- 12. [Analysis and checks](en/sophicfire-12-analysis.md)
  <br><sub>Measuring · Is it sound? · How is its form?</sub>
- 13. [Files and exchange](en/sophicfire-13-files.md)
  <br><sub>The File menu · Bringing files in · Sending files out · Printing</sub>

**Part two · Sophicfire's own tools**

- 14. [Sketch: faces first](en/sophicfire-sketch.md)
  <br><sub>The Sketch tab and Sketch mode · A first block: a face, pushed · Lines split faces; one edge moved makes a roof · Holes, an offset, pushed in · Paint, and the Sketch display · The building tools: walls, windows, doors, roofs</sub>
- 15. [Cut: drawing cutters on faces](en/sophicfire-cut.md)
  <br><sub>Where the Cut tab is · A first cut: a pocket in the top · Seven modes · Live cutters · Fixing cuts, and reusing a cutter</sub>
- 16. [Live: modifiers, fields, cloners](en/sophicfire-live.md)
  <br><sub>The Live tab · The modifier stack · Fields: where a change acts · Cloners · Reference copies</sub>
- 17. [Base surface first: section cages, form handles, conforming](en/sophicfire-base-surface.md)
  <br><sub>Four tools, and the order to use them in · The section cage · Form handles · Details laid onto the base · Fitting the whole to a reference</sub>
- 18. [Code generators and the Generator Sliders panel](en/sophicfire-generators.md)
  <br><sub>What a generator looks like · Running and re-running · Generator Sliders · Safety: whose scripts run</sub>
- 19. [Sculpting](en/sophicfire-sculpt.md)
  <br><sub>The Sculpt tab and Sculpt mode · A mesh ready to sculpt · The brushes used most · Symmetry and masks · Levels and sculpt layers · After sculpting: quad remesh</sub>
- 20. [SDF: smooth forms from parts](en/sophicfire-sdf.md)
  <br><sub>The SDF tab · Adding parts: union, blend, subtract · SDF region: in one place only · Into ordinary objects</sub>
- 21. [Voxels: building block by block](en/sophicfire-voxel.md)
  <br><sub>The Voxel tab · Building by hand · From objects, hollowed, into solids · A picture made solid</sub>
- 22. [Generative: growing lines, wavy ribbons, folded shells, equal distances, membranes, flat panels](en/sophicfire-generative.md)
  <br><sub>The Generative tab · Differential growth · The growth ribbon · The folded shell · Equal distance · Membranes · Flat panels</sub>
- 23. [Bricks: forms built from bricks that fit](en/sophicfire-bricks.md)
  <br><sub>The Bricks tab · From a form to bricks · Plates and colours · Parts list and building steps</sub>
- 24. [Balloons: round-ended tubes and inflating](en/sophicfire-balloon.md)
  <br><sub>The Balloon tab · Drawing a balloon tube · The balloon lab: change balloons after converting · Copies in sets: array, tween, mirror · Breaking and joining · Inflating</sub>
- 25. [Jewelry: rings, stones and settings](en/sophicfire-jewelry.md)
  <br><sub>The Jewelry tab · Stones: twelve cuts · Settings: prongs, bezel, seat · A ring from its parts · A whole piece in one step · Names and clasps</sub>
- 26. [Terrain and OSM: the site first, then the building](en/sophicfire-terrain.md)
  <br><sub>The Terrain tab · Ground from contours · A level pad for a house · Ground from survey points · Brushes: sculpt, paint, scatter · A neighbourhood: ImportOSM</sub>
- 27. [Scale Tools: one set of tools, four scales](en/sophicfire-scale.md)
  <br><sub>The Scale Tools tab · Scale: Scale= · Placing things · Surfaces · Size, balance and making</sub>
- 28. [Form languages: one box, many ways of saying it](en/sophicfire-form-languages.md)
  <br><sub>One language, a few moves · Step by step · How the languages differ · The Form Language window</sub>
- 29. [Architecture: masses, floors, components, styles, structure](en/sophicfire-architecture.md)
  <br><sub>Four steps · The mass: MassForm · Floors: FloorsFromMass · The building: BuildingFromMass · Components: ComponentType · Styles: ArchStyle · Structure</sub>
- 30. [Ornament: tracery, arches, mouldings](en/sophicfire-ornament.md)
  <br><sub>One design: Tracery · Patterns and cut shapes · Onto a surface, into a solid · The plate: TraceryDrawing · Arches, volutes, mouldings</sub>
- 31. [Diagrams and analysis sheets](en/sophicfire-diagrams.md)
  <br><sub>One tile: Diagram · Step diagrams · Analysis sheets: Analysis · Drawings that follow the model: DiagramViews · The Diagram window</sub>
- 32. [Nodes](en/sophicfire-nodes.md)
  <br><sub>The node editor · Graph windows and tools · Reading on</sub>
- 33. [MCP and modelling with AI](en/sophicfire-ai.md)
  <br><sub>What an AI can make · The AI row · Connecting an AI client · Three permission tiers · The tools an AI uses · The method: from an image to commands · Compute with code, land with commands · Talking with the AI: Callout, Markup, Modeling Strategy</sub>
- 34. [Scripting and macros](en/sophicfire-scripting.md)
  <br><sub>From one command line to a program · Macros · Command files · JavaScript scripts · three.js in scripts · Python scripts · Plugins · Examples: a few classic algorithms · Which one to use</sub>
- 35. [The render window: materials, scenes, walks, presentations and physics](en/sophicfire-render.md)
  <br><sub>Opening the render window · Scenes · Materials · Walk · Presentation · Physics</sub>
- 36. [Environment scenes: coast, weather and site](en/sophicfire-environment.md)
  <br><sub>Opening an environment scene · Time and weather · Moving the buildings · The waterline · Ground and plants</sub>

## Sophicfire Nodes

- Foreword: [Sophicfire: 3D modelling infrastructure for AI](en/nodes-foreword.md)
  <br><sub>In one sentence · Why a modeller built for AI · How it differs from the modellers on the market · The difference at a glance · What isn&#x27;t good enough yet · Why &quot;infrastructure&quot;</sub>
- 1. [Hello nodes](en/nodes-01-hello.md)
  <br><sub>Opening the node editor · Placing a node · What a node is made of · Wiring · A first graph: a ring of beads · Drag one number, everything follows · Comments and saving</sub>
- 2. [Anatomy of a graph: parts, data types, wires](en/nodes-02-anatomy.md)
  <br><sub>Data types · A list in one wire · Conversions · Ways of wiring · The four switches of a node</sub>
- 3. [Points, planes and vectors](en/nodes-03-points-vectors.md)
  <br><sub>Points · Points by angle: a spiral · Vectors: direction and length · Planes: a place and a facing · The cross product: a third direction</sub>
- 4. [Attractors: letting distance drive form](en/nodes-04-attractors.md)
  <br><sub>A field and an attractor · Measuring distances · Distance into size · Distance into height · Several attractors</sub>
- 5. [Maths, expressions and conditions](en/nodes-05-math.md)
  <br><sub>Operator nodes · Expression: a formula on one line · Two variables: a rolling field · A condition: levelling off · Rounding: steps</sub>
- 6. [Domains and colour](en/nodes-06-domains-colour.md)
  <br><sub>Domains and ranges · Concentric circles · Colour · Colour by height</sub>
- 7. [Booleans and logic](en/nodes-07-logic.md)
  <br><sub>Comparison · Keeping the Yes · And, Or, Not · Dispatch: two streams · Choose: one by index</sub>
- 8. [Curves](en/nodes-08-curves.md)
  <br><sub>Making curves · Reading curves · Dividing curves · Offsetting curves · From curves to surfaces and solids</sub>
- 9. [What a list is, and how lists match](en/nodes-09-lists.md)
  <br><sub>Indices and items · Item against item · Every item against every item · Matching counts: a ladder · Inputs that take the whole list</sub>
- 10. [Making lists and seeing them](en/nodes-10-list-make-see.md)
  <br><sub>Four ways to make a list · Seeing a list in the viewport · Seeing a list on the canvas · Making a short list longer</sub>
- 11. [Managing and using lists](en/nodes-11-list-manage.md)
  <br><sub>Sorting · Shifting · Weaving · Taking part of a list · Partitioning</sub>
- 12. [Surfaces](en/nodes-12-surfaces.md)
  <br><sub>Lofting · Reading a surface in U and V · Posts on a surface · Panels</sub>
- 13. [Data trees](en/nodes-13-trees.md)
  <br><sub>Without a graft: one row · Grafting: one against all · One run per branch · Flipping and flattening · Trees grow by themselves · How trees pair up</sub>
- 14. [Script nodes](en/nodes-14-script.md)
  <br><sub>A first script: a star · Geometry with dn · Item by item, or the whole list · Python nodes · A node kind of your own</sub>
- 15. [Subnets, node tools and examples](en/nodes-15-subnets-tools.md)
  <br><sub>Comment frames · Subnets · Save as My Node · Tidying and timing · Node examples</sub>
- 16. [The environment-analysis pack](en/nodes-16-analysis.md)
  <br><sub>Sun path · Sun position and shadow · Sunlight hours · Sight lines · Solar radiation and EPW</sub>
- 17. [Letting AI build graphs](en/nodes-17-ai.md)
  <br><sub>Building a twisted tower · How an AI reads a graph · Changing parameters with sliders · Checking problems and reading data · When the AI gets it wrong</sub>
- 18. [Skins and panels](en/nodes-18-panels.md)
  <br><sub>Grid and diagrid · Diamond and hexagon panels · Diamond pyramids · Half-diamond louvres · Flat quads opened by a wave · Round holes in flat plates</sub>
- 19. [Towers and space structures](en/nodes-19-towers.md)
  <br><sub>A twisting tower · Hexagon net and space truss · Random panels on a diagrid</sub>
- 20. [Meshes and subdivision](en/nodes-20-meshes.md)
  <br><sub>Subdivision levels · A smooth frame, thickened · Spikes on a wave · An inflated canopy</sub>
- 21. [Form finding: hanging, tension, inflation](en/nodes-21-formfinding.md)
  <br><sub>How the solver thinks · A chain and an arch · A hanging net · A Voronoi gridshell · Tension · Inflation · A tensioned membrane</sub>
- 22. [Fabrication: ribs and unfolding](en/nodes-22-fabrication.md)
  <br><sub>An egg crate along guides · A radial egg crate · Slots where ribs cross · Layout and numbers · Folded panels · Unroll, number, lay out</sub>
- 23. [A few works by the author](en/nodes-23-works.md)
  <br><sub>A gyroid block · A melted blob, opened into a frame · Sections in random directions · A ring of twisting fins · Bricks on a curved wall</sub>
- Appendix: [Node index and resources](en/nodes-appendix.md)
  <br><sub>Resources · Node index</sub>

## Sophicfire 教程

- 写在前面: [Sophicfire：AI 的三维建模基础设施](zh/sophicfire-foreword.md)
  <br><sub>一句话 · 为什么需要一个“给 AI 用”的建模软件 · 它跟市面上建模软件的不同 · 一眼看区别 · 现在还不够的地方 · 为什么说它是“基础设施”</sub>

**第一部分　基础**

- 1. [界面](zh/sophicfire-01-interface.md)
  <br><sub>窗口 · 命令行 · 改刚做完的东西 · 页、按钮和侧栏 · 面板 · 状态栏</sub>
- 2. [视图、工作平面和捕捉](zh/sophicfire-02-views.md)
  <br><sub>四个视图 · 显示模式 · 工作平面 · 坐标 · 捕捉</sub>
- 3. [选取和可见性](zh/sophicfire-03-select.md)
  <br><sub>点选和框选 · 按类型、按先后选 · 让东西别碍事</sub>
- 4. [曲线](zh/sophicfire-04-curves.md)
  <br><sub>画曲线 · 控制点，还是曲线上的点 · 改出一个轮廓 · 点少一些 · 从物体上取曲线</sub>
- 5. [曲面](zh/sophicfire-05-surfaces.md)
  <br><sub>挤出 · 放样 · 旋转 · 扫掠 · 网格曲面和平面 · 修改曲面 · 顺不顺</sub>
- 6. [实体](zh/sophicfire-06-solids.md)
  <br><sub>基本体 · 布尔运算 · 一个支架 · 推拉和抽壳</sub>
- 7. [SubD 细分](zh/sophicfire-07-subd.md)
  <br><sub>SubD 基本体 · 拉一块面，折一条边 · 切线、内收、切角 · 对称 · 从 SubD 到 NURBS</sub>
- 8. [网格](zh/sophicfire-08-mesh.md)
  <br><sub>从 NURBS 到网格 · 更轻，更整齐 · 网格布尔运算 · 开口的网格和洞</sub>
- 9. [变换、阵列、变形](zh/sophicfire-09-transform.md)
  <br><sub>基本变换 · 阵列 · 变形</sub>
- 10. [图层、属性、组和图块](zh/sophicfire-10-layers.md)
  <br><sub>图层 · 属性 · 组 · 图块</sub>
- 11. [标注、注释和布局](zh/sophicfire-11-drafting.md)
  <br><sub>要画的板 · 尺寸 · 半径、说明和填充 · 实体的平面视图 · 布局</sub>
- 12. [分析和检查](zh/sophicfire-12-analysis.md)
  <br><sub>量 · 完好吗？ · 形怎样？</sub>
- 13. [文件和交换](zh/sophicfire-13-files.md)
  <br><sub>文件菜单 · 带文件进来 · 送文件出去 · 打印</sub>

**第二部分　Sophicfire 自己的工具**

- 14. [Sketch：草图画法和草图显示](zh/sophicfire-sketch.md)
  <br><sub>Sketch 页和 Sketch 模式 · 第一个体块：画面，再推拉 · 一条线切开面，移一条边做屋顶 · 开洞，偏移，推进去 · 上色和 Sketch 显示 · 建筑小工具：墙、窗、门、屋顶</sub>
- 15. [Cut：在面上画刀](zh/sophicfire-cut.md)
  <br><sub>Cut 页在哪 · 第一刀：在顶面开一个槽 · 七种模式 · 刀是活的 · 定下来，再拿出来用</sub>
- 16. [Live：修改器、场、克隆](zh/sophicfire-live.md)
  <br><sub>Live 页 · 修改器堆栈 · 场：修改在哪里起作用 · 克隆器 · 参考副本</sub>
- 17. [底面先行：截面笼子、大形手柄、贴合](zh/sophicfire-base-surface.md)
  <br><sub>四个工具和做事的顺序 · 截面笼子 · 大形手柄 · 细节贴到底面上 · 整体贴合到参考</sub>
- 18. [代码生成器和生成器滑杆](zh/sophicfire-generators.md)
  <br><sub>一个生成器长什么样 · 运行和重跑 · 生成器滑杆 · 安全：谁的脚本能跑</sub>
- 19. [雕刻](zh/sophicfire-sculpt.md)
  <br><sub>Sculpt 页和雕刻模式 · 先准备一个好雕的网格 · 几种常用笔刷 · 对称和遮罩 · 粗细层级和雕刻图层 · 雕完以后：四边形重拓扑</sub>
- 20. [SDF：用部件拼出圆滑的形体](zh/sophicfire-sdf.md)
  <br><sub>SDF 页 · 加部件：并、过渡、减 · SDF 区域：只在一处起作用 · 转成普通物体</sub>
- 21. [体素：一块一块地搭](zh/sophicfire-voxel.md)
  <br><sub>Voxel 页 · 手工搭 · 从物体生成，挖空，转成实体 · 一张图片变成立体</sub>
- 22. [生成：生长的线、波浪带、折板壳、等距划分、膜结构、平板化](zh/sophicfire-generative.md)
  <br><sub>Generative 页 · 差异生长 · 生长波浪带 · 折板壳 · 等距划分 · 膜结构 · 平板化</sub>
- 23. [积木：把形体搭成能拼的砖](zh/sophicfire-bricks.md)
  <br><sub>Bricks 页 · 从形体到积木 · 薄板和颜色 · 零件清单和搭建步骤</sub>
- 24. [气球：圆头管和充气](zh/sophicfire-balloon.md)
  <br><sub>Balloon 页 · 画一根气球管 · 气球工作台：转换之后还能再改 · 成组地复制：阵列、补间、镜像 · 断开和连接 · 充气</sub>
- 25. [Jewelry：戒指、宝石、镶口](zh/sophicfire-jewelry.md)
  <br><sub>首饰页 · 宝石：十二种切工 · 镶口：爪、包镶、切座 · 一枚戒指：手寸、戒臂、一排石 · 一步做整件 · 名字和链扣</sub>
- 26. [地形和 OSM：先有场地，再放房子](zh/sophicfire-terrain.md)
  <br><sub>地形页 · 从等高线生成 · 给房子整一块平台 · 从测量点生成 · 画笔：雕刻、上色、撒树 · 导入一片街区：ImportOSM</sub>
- 27. [通用尺度工具：一套工具，四种尺度](zh/sophicfire-scale.md)
  <br><sub>通用尺度工具页 · 尺度：Scale= · 放东西 · 做表面 · 改大小、站得住、做得出来</sub>
- 28. [造型语言：同一个盒子，不同的说法](zh/sophicfire-form-languages.md)
  <br><sub>一种语言，几个动作 · 一步一步看 · 语言之间的区别 · 造型语言窗口</sub>
- 29. [建筑：体量、楼层、构件、风格、结构](zh/sophicfire-architecture.md)
  <br><sub>四步 · 体量：MassForm · 楼层：FloorsFromMass · 房子：BuildingFromMass · 构件：ComponentType · 风格：ArchStyle · 结构</sub>
- 30. [花饰：窗花格、拱、线脚](zh/sophicfire-ornament.md)
  <br><sub>一个设计：Tracery · 铺成图案，裁出形状 · 包到曲面上，长成实体 · 图版：TraceryDrawing · 拱、涡卷、线脚</sub>
- 31. [图解和分析图](zh/sophicfire-diagrams.md)
  <br><sub>一格图：Diagram · 分步图 · 分析图：Analysis · 跟着模型走的图：DiagramViews · 图解窗口</sub>
- 32. [节点](zh/sophicfire-nodes.md)
  <br><sub>节点编辑器 · 图的窗口、工具 · 接着读</sub>
- 33. [MCP 和 AI 建模](zh/sophicfire-ai.md)
  <br><sub>AI 能做到什么程度 · AI 行 · 连接 AI 客户端 · 三级权限 · AI 用的工具 · 方法：从图片到命令 · 用代码算，用命令落地 · 和 AI 说话：批注、问题标注、建模思路</sub>
- 34. [脚本与宏](zh/sophicfire-scripting.md)
  <br><sub>从一行命令到一段程序 · 宏 · 命令文件 · JavaScript 脚本 · 在脚本里用 three.js · Python 脚本 · 插件 · 例子：几道经典算法 · 该用哪一种</sub>
- 35. [渲染窗口：材质、场景、漫游、演示和物理](zh/sophicfire-render.md)
  <br><sub>打开渲染窗口 · 场景 · 材质 · 漫游 · 演示 · 物理</sub>
- 36. [环境场景：海岸、天气和场地](zh/sophicfire-environment.md)
  <br><sub>打开环境场景 · 时间和天气 · 移动建筑 · 水岸线 · 地形和种植</sub>

## Sophicfire 节点教程

- 写在前面: [Sophicfire：AI 的三维建模基础设施](zh/nodes-foreword.md)
  <br><sub>一句话 · 为什么需要一个“给 AI 用”的建模软件 · 它跟市面上建模软件的不同 · 一眼看区别 · 现在还不够的地方 · 为什么说它是“基础设施”</sub>
- 1. [认识界面和节点](zh/nodes-01-hello.md)
  <br><sub>打开节点编辑器 · 放一个节点 · 节点的组成 · 连线 · 第一张小图：一圈珠子 · 拖一个数，全部跟着变 · 加注释、存文件</sub>
- 2. [节点的组成、数据类型、连线](zh/nodes-02-anatomy.md)
  <br><sub>数据类型 · 一根线里是一列 · 类型转换 · 连线的几种样子 · 节点的四个开关</sub>
- 3. [点、平面、向量](zh/nodes-03-points-vectors.md)
  <br><sub>点 · 用角度做点：螺旋线 · 向量：方向和长度 · 平面：位置加朝向 · 叉积：第三个方向</sub>
- 4. [吸引子：用距离驱动形](zh/nodes-04-attractors.md)
  <br><sub>一片点和一个吸引点 · 量距离 · 距离变成大小 · 距离变成高度 · 好几个吸引点</sub>
- 5. [数学、表达式、条件](zh/nodes-05-math.md)
  <br><sub>运算节点 · 表达式：一行公式 · 两个变量：一片起伏 · 条件：削平 · 取整：台阶</sub>
- 6. [区间和颜色](zh/nodes-06-domains-colour.md)
  <br><sub>定义域和范围 · 一组同心圆 · 颜色 · 按高度上色</sub>
- 7. [布尔和逻辑](zh/nodes-07-logic.md)
  <br><sub>比较 · 只留下“是” · 与、或、非 · 分派：两路各做各的 · 选择：按序号挑一个</sub>
- 8. [曲线](zh/nodes-08-curves.md)
  <br><sub>做曲线 · 读曲线 · 等分曲线 · 偏移曲线 · 从曲线到面和体</sub>
- 9. [列表是什么，列表怎么匹配](zh/nodes-09-lists.md)
  <br><sub>序号和取项 · 一项对一项 · 每一项对每一项 · 数量一样：梯子 · 要整个列表的输入</sub>
- 10. [建列表、看列表](zh/nodes-10-list-make-see.md)
  <br><sub>四种做列表的办法 · 在视口里看列表 · 在画布上看列表 · 把短列表变长</sub>
- 11. [管列表、用列表](zh/nodes-11-list-manage.md)
  <br><sub>排序 · 错位 · 编织 · 取一部分 · 分段</sub>
- 12. [曲面](zh/nodes-12-surfaces.md)
  <br><sub>放样 · 在 U、V 上读曲面 · 在曲面上立杆 · 嵌板</sub>
- 13. [数据树](zh/nodes-13-trees.md)
  <br><sub>不嫁接：一排 · 嫁接：一对全部 · 每枝算一次 · 翻转和压平 · 树自己长出来 · 配对规则</sub>
- 14. [脚本节点](zh/nodes-14-script.md)
  <br><sub>第一个脚本：星形 · 用 dn 做几何 · 一项一项，还是整列 · Python 节点 · 存成自己的节点种类</sub>
- 15. [子网、节点工具和示例](zh/nodes-15-subnets-tools.md)
  <br><sub>注释框 · 子网 · 存为我的节点 · 排整齐、看用时 · 节点示例</sub>
- 16. [环境分析包](zh/nodes-16-analysis.md)
  <br><sub>日照路径 · 太阳位置和阴影 · 日照时数 · 视线 · 太阳辐射和 EPW</sub>
- 17. [让 AI 搭节点图](zh/nodes-17-ai.md)
  <br><sub>搭一座扭转的塔 · AI 怎么读图 · 用滑块改参数 · 查问题、看数据 · 做错时</sub>
- 18. [表皮与嵌板](zh/nodes-18-panels.md)
  <br><sub>方格网和斜交网格 · 菱形嵌板和六边形嵌板 · 菱形棱锥 · 半菱形百叶 · 平的四边形，用波打开 · 平板上开圆孔</sub>
- 19. [塔与空间结构](zh/nodes-19-towers.md)
  <br><sub>扭转的塔 · 六边形网和双层网架 · 斜交网格上的随机嵌板</sub>
- 20. [网格与细分](zh/nodes-20-meshes.md)
  <br><sub>细分的级数 · 光滑的框，加厚 · 按波长出的尖刺 · 充气的顶棚</sub>
- 21. [找形：悬挂、张拉、充气](zh/nodes-21-formfinding.md)
  <br><sub>求解器怎么想 · 悬链和拱 · 悬挂的网 · 泰森网壳 · 张拉 · 充气 · 张膜</sub>
- 22. [加工：肋板与展开](zh/nodes-22-fabrication.md)
  <br><sub>沿导线的蛋格 · 放射的蛋格 · 相交处开槽 · 排板和编号 · 折板 · 展开、编号、排板</sub>
- 23. [作者的几件作品](zh/nodes-23-works.md)
  <br><sub>螺旋曲面块 · 融合的团，开成框 · 随机方向的截面 · 扭转的鳍环 · 弯墙上的砖</sub>
- 附录: [节点索引、资源](zh/nodes-appendix.md)
  <br><sub>资源 · 节点索引</sub>
