# Changelog

Sophicfire 的每个正式版在这里各有一节，中英两份，发布说明由 `tools/release/notes.py` 从这里生成（`docs/commands/release.md`）。
版本号按语义化版本：修 bug 升第三位，加功能升第二位，文件或插件不兼容时升第一位。

Each stable release of Sophicfire has a section here, in Chinese and English; the release notes are made from it by
`tools/release/notes.py` (`docs/commands/release.md`). Semantic versioning: fixes raise the third number, new features
the second, changes that break files or plug-ins the first.

## 0.6.1 - 2026-12-31

### 中文

- **Linux 版：** 第一次有 Linux 版：64 位，Ubuntu 24.04 或同样新的发行版。解开 `.tar.xz`，运行里面的 `Sophicfire`；建模、节点、AI 控制和文件格式都和别的系统一样，暂时没有渲染窗口，也不会自己检查更新。
- **材质和贴图：** 打开带材质的 `.3dm` 再保存，材质、内嵌的图片和贴图位置都留着，复制、粘贴、导入也跟着物体走；以前一存就没了。这些材质只是保留，在 Sophicfire 里还看不到。
- **线框视图：** 俯视等视图的线框里，下面的线不再盖住上面的线；以前桥面的线会把拱肋挡掉大半。用绘制顺序命令排过的，仍按排好的来。
- **打开文件：** 打开后，各个视图直接显示整个模型；以前模型离原点远或很大时，正交视图可能只看到网格。
- **零面积面：** `printable` 检查和 `MeshRepair` 判断零面积面，换单位结果也一样；以前同一个网格，厘米报 11 个，毫米一个没有。真有的话，会说是哪几个面、在哪里、按多小算。
- **大模型不再卡住：** 保存、自动保存和 AI 的检查改在后台做，所有窗口照常响应；以前一个 37 万面的网格，保存停约 4 秒，检查停近半分钟。保存超过半秒时，本窗口会显示“正在保存”。
- **自动保存：** 新的一份写完整了才替换上一份，写到一半出错也不会丢掉上一份。
- **壁厚：** 壁厚分析和检查快了好几倍，读数不变。
- **随机形体：** 同一个种子在 Mac、Windows、Linux 上建出同一个结果；以前斜板交叉的建筑、散布的天窗和立柱、裂纹等，换个系统可能不一样。
- **节点：** Stack Data、Sift Pattern、Pick and Choose、Numbers to Points、Pipe Variable 的输入里有空项时不再崩溃，空项略过并提示。

### English

- **Linux:** the first Linux version: 64-bit, Ubuntu 24.04 or another distribution as recent. Unpack the `.tar.xz` and start `Sophicfire` in it. Modeling, nodes, AI control and file formats are the same as on the other systems; there is no render window yet, and it does not look for updates itself.
- **Materials and textures:** opening a `.3dm` with materials and saving it keeps the materials, the embedded images and where the textures lie, and they go along when objects are copied, pasted or imported; saving used to drop them. They are kept only: Sophicfire does not show them yet.
- **Wireframe:** in Top and the other views, lines underneath no longer cover the lines above them; a bridge's deck used to hide most of its arch ribs. Where the draw order commands were used, their order still holds.
- **Opening a file:** every view shows the whole model at once; with a model far from the origin, or a large one, the parallel views could show nothing but the grid.
- **Faces with no area:** the `printable` check and `MeshRepair` find the same ones in every unit; the same mesh used to have 11 in centimetres and none in millimetres. When there are some, the check says which faces, where, and how small counts.
- **Large models no longer freeze the windows:** saving, autosaving and an AI client's checks work in the background and every window goes on answering; with a mesh of 370,000 faces, saving used to stop them for about 4 seconds and a check for nearly half a minute. When saving takes more than half a second, its window says so.
- **Autosave:** a new autosave replaces the last one only when it is written whole, so one that fails half way loses nothing.
- **Wall thickness:** the analysis and the checks are several times faster, with the same readings.
- **Random forms:** the same seed makes the same result on the Mac, Windows and Linux; buildings of crossing blades, scattered skylights and posts, cracks and the like could differ from one system to another.
- **Nodes:** Stack Data, Sift Pattern, Pick and Choose, Numbers to Points and Pipe Variable no longer crash when an input holds an empty item; it is left out, with a warning.

## 0.6.0 - 2026-12-30

### 中文

- **演示分镜：** Render 菜单多了“演示分镜...”（`PresentationBoard`），把渲染窗口的演示排成分镜：每个镜头一张画面，标题、说明和时长直接在上面写；拖动换位置，可以分场，整场一起移动。模型改过以后，旧画面会标出来，点“更新画面”重画。
- **分镜表 PDF：** 演示可以导出成 PDF 发给别人看：A4、A3 或 16:9，每页 3、6 或 9 格，导出前能预览。文字可以选中和搜索。
- **演示里的太阳：** 日光、水岸场景里，每一站的太阳时刻和“太阳在走”现在起作用了：影子、天空和水面的反光跟着变，视频里也一样；太阳按当天真实的路线走。改太阳设置时，这两个场景也马上跟着变。太阳落山的时刻，或用了自带灯光的场景（摄影棚、夜景），会在旁边说明。
- **气球的撤销：** 在 Balloon 面板里改过数字之后，⌘Z 能撤销了（以前被数字框吃掉）；离开气球工作台再回来，或刚离开就按 ⌘Z，都能接着撤销；撤销“转换”时，气球回到工作台继续改，不再丢失。
- **气球的对称：** Balloon 面板多了“对称”X / Y / Z（按 X 键开关）：画一边，另一边同时出来；拖点、移动、改粗细和颜色、断开、连接、删除，两边一起变；正中的气球保持在正中。对称面可以“对准选中的”气球。
- **气球的镜像：** 在气球工作台里可以直接用 `Mirror`：点一条线的起点和终点，镜像副本会先预览。以前会结束工作台，气球从视图里消失。Balloon 页的断开、连接、补间、阵列按钮在工作台里也能用了。
- **Shift + 右键平移：** 在视图里按住 Shift 和右键拖动，现在能平移了；以前一按下就弹出捕捉菜单，之后视图会自己跟着鼠标转，按住中键（滚轮）拖动也平移不了，这个也修好了。Shift + 右键单击才弹菜单：命令进行中是一次性捕捉，平时是光标下物体的菜单。环境场景的 Site tools 打开时，Shift + 右键拖动也是平移。
- **渲染窗口的视角：** 关掉“跟随视口”以后，换到用 WebGPU 画的场景（或换回来），视角留在原处；以前会跳到很远，模型只剩一个小点。
- **中文界面：** 演示里“停留”以前显示成“拉索”，“直接切换”显示成“剪切”，已改正。

### English

- **Presentation Board:** Render > Presentation Board... (`PresentationBoard`) lays the render window's presentation out as a storyboard: a picture for each stop, with its title, caption and time written right on it; drag to reorder, group stops in sections and move a whole section. Pictures that no longer match the model are marked, and Update Pictures draws them again.
- **Storyboard PDF:** a presentation can be exported as a PDF to send: A4, A3 or 16:9, 3, 6 or 9 stops on a page, with a preview first. Its text can be selected and searched.
- **The sun in a presentation:** in the Daylight and Waterfront scenes a stop's sun hour and The sun going round now work: the shadows, the sky and the glitter on the water follow, in videos too, along the sun's real path that day. Changing the Sun settings moves the sun in these scenes at once. An hour with the sun down, or a scene with lights of its own (Studio, Night), is said beside it.
- **Undoing balloons:** Cmd+Z works after changing a number in the Balloon panel (the number field used to swallow it); undo goes on after leaving the balloon lab and coming back, or pressed right after leaving it; undoing Convert puts the balloons back into the lab instead of losing them.
- **Balloon symmetry:** the Balloon panel has Symmetry X, Y and Z (key X: on and off): draw one side and the other is drawn with it; dragging points, moving, radius, colour, Break, Join and Delete change both; a balloon in the middle stays in the middle. Through selected puts the plane through the middle of a balloon.
- **Mirroring balloons:** `Mirror` works inside the balloon lab: click the start and the end of a line, with the mirrored copies previewed. It used to end the lab, and the balloons went from the view. The Balloon tab's Break, Join, Tween and Array buttons work inside the lab too.
- **Shift + right-drag pans:** dragging with Shift and the right button pans a view again; it used to open the snap menu as soon as the button went down, and after that the view turned with the mouse and the middle button (the wheel) no longer panned. A Shift + right-click without a drag opens the menu: the one-shot snaps while a command runs, otherwise the menu of the object under the cursor. With Site tools open in an environment scene, Shift + right-drag pans too.
- **The render window's camera:** with Follow viewport off, changing to a scene drawn with WebGPU (or back) keeps the camera where it is; it used to jump far away, the model a dot.

## 0.5.1 - 2026-12-29

### 中文

- **IFC 导出：** 用 `BuildingFromMass` 和 `ArchStyle` 做的建筑，导出后墙、楼板、窗、幕墙、楼梯、屋顶各有自己的类别，不再全是通用构件；阳台归在它自己那一层；没有楼层物体时，按建筑的各层写出楼层。
- **结构构件：** 画成实体的梁柱，面的朝向原来是反的，已改正；导出 IFC 后核对体积，不再误报不一致。
- **网格布尔：** 在同一个网格上连着切很多次，不再越切越慢（连减 40 个球，从 217 秒降到 16 秒）；切的时候有进度，可以中途取消，取消后模型不变。
- **ProjectToTarget：** 目标上有洞、网格在那里还盖着一层皮时，这层皮留在原处，不再被扯成长条；命令会说明洞的位置和宽度，以及怎么开洞。
- **笼子（Cage）：** 笼子的框可以捕捉了：角、边的中点、边上任意位置；控制点打开时，控制网格的点和线也可以。
- **剖切面：** 剖切面的框也可以捕捉了：角、边的中点、边上任意位置。
- **气球：** 转换出来的管和画的时候一样了：短管、急弯和点挨得很近的地方，以前会起棱、收腰。以前转换的气球放回工作台再转换一次就会变好。
- **气球：** 转换之后还能按气球编辑：选中后点 Balloon 面板的“编辑点”，或在工作台里直接点它，改点、半径、颜色，断开、连接、删除都行；选中后在面板里改“半径”，气球马上变粗变细；再转换时改的是原来的物体，图层、名字和编号不变。
- **气球：** 整体移动、旋转或缩放过的气球，断开、连接、补间时按它现在的位置和粗细来。
- **脚本：** 一段脚本连续做很多物体时，内存不再成倍上涨。以前约 50 到 70 个气球就会触发内存保护、整批撤回，现在一次 150 个也能做完；脚本做完后给出结果也快得多（75 个短气球从 45 秒降到 6 秒）。
- **在透视图里标立面：** `Dim`、`DimAligned` 量墙上的宽和高时，尺寸立在墙面上，尺寸线就在光标所在的位置；以前会躺到地上，光标移到天空里还会不显示。离地的水平边，往上拉就立着，往旁边拉就水平着出去。选得不对时按 Tab 换成平躺或立起来，也可以输入离开的距离。
- **捕捉标注的线：** 尺寸线的两头、中点和线上任意处都能捕捉，尺寸界线可以沿着捕捉，几排尺寸很容易对齐。
- **标注的控制点：** 选中尺寸或引线后 `PointsOn`，可以拖量的点、尺寸线和数字，数值跟着变。
- **导出 `.skp`：** 标注和文字也带过去了，以前在 SketchUp 里看不到。直线标注成为 SketchUp 自己的尺寸，文字、引线和圆点成为它的文字；半径、角度等标注是边线加文字。颜色和字体用 SketchUp 自己的设置。
- **渲染窗口：** AI 写的场景（“文档里的场景”），换到其他场景后不再消失：它一直留在场景列表里，随时能选回来，也随文件保存。以前换走就被覆盖了。
- **EqualDistance：** 有些间距下会悄悄少掉几条条带（留下一圈空缺），已改正；万一还有做不出来的，命令会说明。

### English

- **IFC export:** a building made with `BuildingFromMass` or `ArchStyle` goes out with its walls, slabs, windows, curtain walls, stairs and roofs in their own classes, no longer all as generic elements; a balcony is in the storey it belongs to; when the model has no levels, the file's storeys are the building's.
- **Structure members:** the faces of members drawn as solids looked inward and now look outward; an IFC export of them no longer reports a volume that differs.
- **Mesh Booleans:** cutting the same mesh many times no longer gets slower with each cut (40 balls taken away: 16 s, was 217 s); the work shows its progress and can be cancelled, which leaves the model unchanged.
- **ProjectToTarget:** where the target has a hole and the mesh still has a skin over it, the skin stays where it was, no longer pulled into long slivers; the command says where the holes are, how wide, and how to open them.
- **Cage:** object snaps work on a cage's frame: its corners, the middle of an edge, anywhere along an edge; with its control points shown, the points and lines of its net too.
- **Clipping planes:** object snaps work on a clipping plane's frame: its corners, the middle of a side, anywhere along a side.
- **Balloons:** converted tubes have the shape that was drawn; short tubes, tight bends and points close together used to come out with ridges and waists. Balloons converted before are put right by taking them into the lab and converting again.
- **Balloons:** converted balloons can be edited as balloons again: select them and press Edit in the Balloon panel, or click them in the lab, then change points, radius and colour, break, join or delete. With a balloon selected, the panel's Radius makes it thicker or thinner at once. Convert changes the same objects, with their layers, names and IDs kept.
- **Balloons:** a balloon moved, turned or scaled as an object is broken, joined and tweened where it is now and at its present thickness.
- **Scripts:** a script that makes many objects one after another no longer drives the memory up many times over. About 50 to 70 balloons used to reach the memory guard, which took all of them back; 150 in one go now work. The script's answer comes much sooner too (75 short balloons: 6 s, was 45 s).
- **Dimensions on an elevation in Perspective:** `Dim` and `DimAligned` of a width or a height on a wall stand in the wall's plane, their line where the cursor is; they used to lie on the ground, and nothing showed with the cursor over the sky. A level edge above the ground: pulled up, it stands; pulled aside, it goes out level. Tab lays one flat or stands it up when the choice is not the one wanted, and a distance can be typed.
- **Snaps on dimensions:** the ends and the middle of a dimension line, and anywhere along it and its extension lines, so rows of dimensions line up easily.
- **Control points on dimensions:** `PointsOn` on a dimension or a leader, then drag the points it measures, its line or its number; what it measures follows.
- **Exporting `.skp`:** dimensions and texts go along; they used to be left out, so SketchUp showed none. Linear dimensions become SketchUp's own, and texts, leaders and dots its texts; radius, angle and the other dimensions are edges with a text. Colours and fonts are SketchUp's own settings.
- **Render Window:** a scene written by AI (Document scene) no longer disappears when another scene is chosen: it stays in the scene list, can be chosen again and is saved with the file. Choosing another scene used to overwrite it.
- **EqualDistance:** at some spacings a few strips were left out without a word, leaving a gap round the object; they are all made now, and the command says so if one ever cannot be.

## 0.5.0 - 2026-12-26

### 中文

能和 CAD、BIM 软件互换文件了：STEP、IGES、IFC 都能读写。Sculpt 有了自己的面板和更多工具，几百万个面也能雕。很多慢的地方变快了。

- **STEP 和 IGES：** 导入是精确的曲面和实体，可以直接倒圆角、做布尔；导出后会自动读回来核对。
- **IFC：** 导入建筑模型，每个构件一个物体，按楼层和类别分图层，门窗洞已经挖好，属性留在物体上；也能导出，图块实例写成装配体，同一个图块的形体在文件里只写一份；读进来的装配体再导出仍是装配体。
- **USD 导入，材质和贴图：** 可以读入 USD 文件，文本和二进制的（`.usda`、`.usdc`、`.usdz`）都直接读，Mac 和 Windows 都行。导出 glTF、USD、OBJ 时带上贴图坐标和材质图片；从这些格式导入的颜色、材质和贴图会保留，再导出时一起带走。
- **Sculpt：** 右侧有自己的面板，开始雕刻时单个视图铺满。新增细分层级、雕刻图层、按规则遮罩、用平面或曲线切开，以及做硬表面的 Trim、Planar、Polish、Line 笔刷。画笔跟得上鼠标，进出几百万个面的网格快了很多。
- **AI 也能雕刻：** AI 可以按坐标、半径和深度下笔，每一笔都报告实际改了多少，还能和参考模型比较、贴到参考模型上。
- **QuadRemesh：** 左右对称的物体，四边形也保持对称；大网格更快，点 Cancel 很快就停；结果不好时会直接说明。
- **Membrane：** 改过的膜再做时，面数和形状不再变；桥接可以设排数、换方向；加厚度后角和尖顶位置正确。
- **Generative：** 每个工具点一下按钮就打开面板，告诉你下一步做什么。
- **花窗格面板：** 点例图就能做出一个设计，拖滑块实时变化，可以回放作图过程。
- **环境场景：** 材质的贴图会显示出来，树不再发黑，多了温带植物和春夏秋三季。
- **布尔、倒圆角和裁切：** 一组困难情况里原来失败的 9 种都修好了，比如实体里挖空腔、互相交叉的切割、很薄的壁。
- **建筑风格、形式语言、音乐到形式：** 逐个检查，改正了不准的地方。
- **检查和最近点：** 边或曲线带折角时，找最近点有时会找错，检查因此把好的墙报成坏的，已修正。
- **更快、更省内存：** 启动更快；很多零件的 SDF、几千个节点的画布、大模型的显示都更快；同时显示几百个 SubD 不再占满内存。
- **AI 连接（MCP）：** 命令超时以后，后面的回答不再错位；长命令能看到进度，也能中途停下。
- **脚本：** 支持较新的 JavaScript 写法；更多 three.js 形体能变成 NURBS。
- **界面：** 固定为浅色，系统设成深色时图标也看得清。
- **Live Sync：** 状态条不再越变越宽、把窗口撑开。
- **教程：** 更新了文件、雕刻、花窗格和 Generative 几章；快捷键后面的括号里写了 Windows 的按键。

目前的限制：STEP 和 IGES 不带网格，SubD 写成 NURBS 曲面；IFC 里少数构件的形状读不了，会说明数量；USD 不读动画、相机和灯光；FBX 还不支持。

### English

Files can now be exchanged with CAD and BIM programs: STEP, IGES and IFC are read and written. Sculpt has a panel of its
own and more tools, and copes with meshes of millions of faces. Many slow places are faster.

- **STEP and IGES:** they come in as exact surfaces and solids, ready for fillets and Booleans; an exported file is read
  back and checked.
- **IFC:** a building comes in with one object for each element, layers by storey and class, door and window openings
  already cut and its properties kept on the objects; IFC is written too, a block instance as an
  assembly of its parts with the block's bodies in the file once; an assembly read from a file is an assembly again
  when written.
- **USD import, materials and images:** USD files can be read, text and binary
  (`.usda`, `.usdc`, `.usdz`), on the Mac and on Windows. glTF, USD and OBJ exports carry texture coordinates and the
  materials' images; colours, materials and images that come in with these formats are kept and go out again.
- **Sculpt:** a panel of its own on the right, and one view fills the area as sculpting begins. New: subdivision levels,
  sculpt layers, masks by rule, cutting with a plane or a curve, and the hard-surface brushes Trim, Planar, Polish and Line.
  Strokes keep up with the mouse, and entering and leaving meshes of millions of faces is much faster.
- **AI can sculpt too:** strokes by coordinates, radius and depth, each reporting how much it really changed, with
  comparison against a reference model and projection onto it.
- **QuadRemesh:** objects that are the same on both sides get quads that are the same on both sides; large meshes are
  faster, Cancel stops it quickly, and a poor result is said to be poor.
- **Membrane:** an edited membrane taken again keeps its faces and shape; a bridge has a number of rows and can be joined
  the other way round; with a thickness, corners and tips are where they should be.
- **Generative:** every tool opens its panel at one click and says what to do next.
- **Tracery panel:** click an example picture to make a design, drag its sliders and see it change, replay the
  construction.
- **Environment scenes:** the materials' images are shown, trees are no longer nearly black, and there are temperate
  plants in spring, summer and autumn.
- **Booleans, fillets and trims:** the nine failures in a set of hard cases are fixed, such as a hollow inside a solid,
  cuts that cross one another and very thin walls.
- **Architectural styles, form languages and music to form:** checked one by one, and corrected where they were inaccurate.
- **Checks and nearest points:** the nearest point of a curve or an edge with corners was sometimes the wrong one, and good
  walls were reported as not valid because of it; fixed.
- **Faster, with less memory:** start-up, SDF objects of many parts, node canvases of thousands of nodes and the display of
  large models are faster; showing hundreds of SubDs at once no longer fills the memory.
- **AI connection (MCP):** after a command times out, later answers no longer get mixed up; long commands show their
  progress and can be stopped.
- **Scripts:** newer JavaScript can be used; more three.js shapes become NURBS.
- **Interface:** always light, so icons stay readable when the system is set to dark.
- **Live Sync:** its status no longer grows until it pushes the window apart.
- **Tutorials:** the chapters on files, sculpting, tracery and the Generative tools are updated, and
  shortcuts give the Windows keys in brackets.

Limits for now: STEP and IGES carry no meshes, and a SubD is written as NURBS surfaces; a few kinds of IFC shapes are not
read, and the report says how many; animation, cameras and lights in USD are not read; FBX is not supported yet.

## 0.4.0 - 2026-12-22

### 中文

现在可以直接打开、导入和导出 SketchUp 的 `.skp` 文件。Mac 和 Windows 都有，电脑上不需要装 SketchUp。

- **打开和导入 `.skp`：** 用 Open、Import，或者把文件拖进窗口。组件变成图块，群组还是群组，标签变成图层，场景变成命名视图，隐藏的物体仍是隐藏的。面数不多的部分可以直接用 PushPull 推拉，面很多的部分变成网格。Save 存成 `.3dm`，不会改动原来的 `.skp`。
- **导出 `.skp`：** Export 和 ExportAll 可以选 `.skp`，SketchUp 2017 和以后的版本都能打开。曲面变成柔化过的小平面。写完会自动读回来核对。
- **大文件：** 在单独的进程里读写，文件损坏或内存不够时，不影响正在做的模型。实测 1200 万个面的文件约 1 分钟读完。
- **导入带图块的 `.3dm`：** 图块现在会一起进来，以前是空的。
- **Rendered 显示模式：** Sketch 物体现在按每个面自己的颜色显示。
- **教程：** 第 13 章“文件”加了 SketchUp 文件的说明。

目前的限制：贴图只取平均颜色；尺寸、文字和剖切面不读，读完会说明漏了几个；很老的文件（SketchUp 8 一类）可能要先在 SketchUp 里另存一次；很小的模型（比如首饰）导出前先放大，小于 0.025 毫米的细节会丢。

### English

SketchUp's `.skp` files can now be opened, imported and exported directly, on the Mac and on Windows, without SketchUp
on the computer.

- **Open and import `.skp`:** with Open, Import, or by dragging the file into the window. Components become blocks,
  groups stay groups, tags become layers, scenes become named views, and what is hidden stays hidden. Parts with few
  faces can be pushed and pulled at once with PushPull; parts with very many become meshes. Save makes a `.3dm`; the
  original `.skp` is not changed.
- **Export `.skp`:** Export and ExportAll offer `.skp`, for SketchUp 2017 and later. Curved surfaces become small flat
  faces with softened edges. Each file is read back and checked after it is written.
- **Large files:** read and written in a process of their own, so a damaged file or too little memory does not touch the
  model you are working on. Tried: a file of 12 million faces in about a minute.
- **Importing a `.3dm` with blocks:** the blocks now come in with it; they were empty before.
- **Rendered display mode:** Sketch objects now show each face in its own colour.
- **Tutorials:** chapter 13 on files covers SketchUp files.

Limits for now: a texture comes in as its average colour; dimensions, texts and section planes are left out, and the
report says how many; very old files (SketchUp 8 and the like) may have to be saved again in SketchUp first; enlarge very
small models (jewelry, for example) before exporting, as detail under 0.025 mm is lost.

## 0.3.0 - 2026-12-19

### 中文

渲染窗口新增环境场景：把建筑放到海边、海岛或林间，有海浪、云、风雨雪、地形和植物，还能直接在画面里改场地。Mac 和 Windows 都有。

- **环境场景：** 渲染窗口的“场景”里多了海岸、海岛、内陆。2 公里见方的场地，有海浪、沙滩、树林和草地。漫游、演示、存图、录视频和材质面板都照常用。
- **时间和天气：** Environment 面板调一天里的时间（有夜景）、云、雾、雨、雪和风，拖动时马上看到。改动随文件保存，可以撤销。
- **Site tools（场地工具）：** 在画面里移动、转动、升降建筑；拖水岸线；堆高、挖低、压平地面；画沙地、泥土、岩石；种草、花、树和棕榈，也都能擦掉。
- **单独移动一栋房子：** 在 Sophicfire 里把一栋房子编成一组，就能在环境场景里只拖动这一栋，模型里的物体跟着移动，一步撤销。
- **WebGPU 场景：** AI 写的场景代码可以用 WebGPU，适合大量粒子一类的效果；电脑不支持时自动改用 WebGL。
- **Windows：** 渲染窗口里按 Ctrl+Z、Ctrl+Y、Ctrl+S 也有效；窗口打开时不再有一部分在屏幕外。
- **移动和旋转细分物体更快：** 一栋曲面别墅移动后的停顿从约 2.4 秒降到约 0.3 秒。
- **教程：** 新增第 36 章“环境场景”。

环境场景很吃显卡。Mac 需要 macOS 26；Windows 需要支持 Direct3D 12 的显卡，显卡驱动和 Microsoft Edge WebView2 保持最新。实测 RTX 2080 Ti 约 60 帧每秒，Quadro M2200 约 12 帧每秒。其他场景的要求低得多。

### English

Environment scenes in the render window: the building by the sea, on an island or among trees, with waves, clouds, wind,
rain, snow, terrain and plants, and a site you change right in the picture. On the Mac and on Windows.

- **Environment scenes:** Coast, Island and Inland under Scene in the render window: a site 2 km square with waves, a
  beach, woods and grass. Walk, Presentation, pictures, videos and the Materials panel work there as usual.
- **Time and weather:** the Environment panel sets the time of day (night too), clouds, fog, rain, snow and wind, shown
  as you drag. Changes are saved with the file and can be undone.
- **Site tools:** move, turn and lift the building in the picture; drag the waterline; raise, lower and flatten the
  ground; paint sand, earth and rock; plant grass, flowers, trees and palms, and erase any of them.
- **One house by itself:** group a house in Sophicfire and only that one moves when you drag it in an environment
  scene; its objects move in the model too, one undo step.
- **WebGPU scenes:** scene code written by AI may draw with WebGPU, for things like very many particles; a computer
  without it falls back to WebGL.
- **Windows:** Ctrl+Z, Ctrl+Y and Ctrl+S work from inside the render window; the window no longer opens partly off the
  screen.
- **SubD objects move and rotate faster:** the pause after moving a curved house went from about 2.4 s to about 0.3 s.
- **Tutorials:** a new chapter 36 on environment scenes.

Environment scenes ask a lot of the graphics card. The Mac needs macOS 26; Windows needs a graphics card with Direct3D 12,
its driver and Microsoft Edge WebView2 up to date. Tried: an RTX 2080 Ti at about 60 frames per second, a Quadro M2200 at
about 12. The other scenes ask for much less.

## 0.2.0 - 2026-12-17

### 中文

新增渲染窗口：模型直接出效果图、做动画、漫游、演示，还能做倒塌和破坏的物理模拟。Mac 和 Windows 都有（Windows 上用系统自带的 Microsoft Edge WebView2）。

- **渲染窗口：** 渲染 > Render Window...，模型实时出图，浮在主窗口上方，跟着视口转。内置影棚、日光、夜景等场景；可以存图、录视频。AI 也可以给它写场景代码。
- **材质：** 按图层和物体的名字自动配材质（玻璃、金属、混凝土、木、石……）。右侧栏新增材质库，108 种现成材质分 12 组，点一下就给选中的物体或图层换上；支持自己的贴图（颜色、法线、粗糙度、AO）。阳光能透过有色玻璃，在地上投下彩色的光。
- **夜景：** 玻璃按楼层和开间亮灯，有辉光。
- **漫游：** 第一人称走进模型（WASD 走、鼠标看、空格跳、Shift 跑），会撞墙、能上台阶。
- **演示：** 把命名视图排成一页页，镜头在页与页之间平滑飞过，可全屏放映，也能导出每页的图片和整段视频。
- **物理：** 模型变成受重力的刚体，相接的物体粘在一起、受力过大就断开：抽掉一排柱子，楼板会塌下来。可以抽掉柱子、甩破拆球、爆破、地震、刮风，结果可以存回模型（一步撤销）。大模型（800 个物体以上）自动分块计算，桥一类的模型也能实时跑。只用于出图和演示，不是结构计算。
- **场景里多出来的形体：** 场景代码加了模型里没有的东西（树、车……）时，渲染窗口会提示，可一键加进模型。
- **脚本：** JavaScript 脚本里可以直接用 three.js 的几何，`dn.addThree` 把它加进模型，能精确转成 NURBS 的就转成 NURBS（例如挤出的椭圆倒角），其余的成为网格；也能用它的附加库和系统字体。
- **四视图更流畅：** 转动透视视图时，其他三个视图不再跟着重画；大模型下拖动视角从每次约 160 毫秒降到约 25 毫秒。
- **教程：** 新增“渲染窗口”一章，脚本一章补了 three.js。

### English

A render window: pictures, animation, walks and presentations straight from the model, and physics for collapse and
destruction, on the Mac and on Windows (where it runs in Microsoft Edge WebView2, part of Windows 10 and 11).

- **Render window:** Render > Render Window... shows the model rendered live, floating above the main window and
  following the viewport. Built-in Studio, Daylight, Night and other scenes; save images and record videos. An AI can
  write scene code for it too.
- **Materials:** materials chosen from layer and object names (glass, metals, concrete, wood, stone ...). A Materials
  panel in the right sidebar: 108 ready materials in 12 groups, applied to the selection or a layer with a click; your
  own textures (colour, normal, roughness, AO). Sunlight passes through tinted glass and throws coloured light.
- **Night:** glass lit storey by storey and bay by bay, with a glow.
- **Walk:** walk through the model in first person (WASD, mouse to look, Space to jump, Shift to run); walls stop you,
  stairs take you up.
- **Presentation:** named views as stops, the camera gliding from one to the next; play it full screen, or export each
  stop as a picture and the whole as a video.
- **Physics:** the model as rigid bodies under gravity; touching objects are glued and break apart when strained,
  so slabs come down when a row of columns is taken away. Take a
  column away, swing a wrecking ball, set off a blast, shake the ground or let the wind blow, and keep the result in the
  model (one undo step). Large models (over 800 objects) run in chunks, so a whole bridge runs in real time. For pictures
  and presentations, not structural engineering.
- **Forms the scene adds:** when scene code adds things the model lacks (trees, cars ...), the render window says so and
  adds them to the model with one click.
- **Scripts:** JavaScript scripts can use three.js geometry; `dn.addThree` puts it in the model as exact NURBS where it
  has an exact form (an extrusion's elliptical bevel, for one) and as meshes elsewhere; its add-ons and the system's
  fonts work too.
- **Smoother four views:** turning the Perspective view no longer repaints the other three; on a large model a drag step
  went from about 160 ms to about 25 ms.
- **Tutorials:** a new chapter on the render window; the scripting chapter covers three.js.

## 0.1.1 - 2026-12-16

### 中文

大模型下快了很多，修了影子和两种建筑风格。

- **大模型更快：** 拿一个约 7800 个实体的模型测：隐藏 24 秒 → 0.04 秒，取消隐藏 69 秒 → 0.15 秒；旋转视图时画面的绘制时间从每帧 16 毫秒降到 1.3 毫秒；打开 13 秒 → 5 秒，保存 5 秒 → 0.6 秒。大场景里点选和鼠标悬停也更快。
- **Markup 更快：** 保存标注从约 40 秒降到不到 2 秒，模型在后台一起存下。
- **影子：** 太阳低时，地面上的影子不再被一条直线切掉。
- **中式屋檐：** 翼角由屋面本身起翘，不再是转角处一块平板；瓦垄在各段之间对齐。
- **骑楼：** 上层楼压在柱廊上，廊下是有顶的走道。

### English

Much faster with large models; shadows and two architectural styles fixed.

- **Large models:** measured on a model of about 7,800 solids: Hide 24 s → 0.04 s, Show 69 s → 0.15 s; drawing a frame while
  orbiting 16 ms → 1.3 ms; opening 13 s → 5 s, saving 5 s → 0.6 s. Picking and hovering in large scenes are quicker too.
- **Markup:** saving a markup takes under 2 s instead of about 40 s; the model is saved with it in the background.
- **Shadows:** with a low sun, the shadows on the ground are no longer cut off by a straight line.
- **Chinese eaves:** the corners turn up in the roof itself, not as a flat plate at the corner; tile rows line up across
  the roof's parts.
- **Qilou (arcade shophouse):** the upper floors run out over the arcade on its columns, with a covered walkway beneath.

## 0.1.0 - 2026-12-14

### 中文

第一个公开版本：给 AI 用的三维建模软件，人在窗口里看着、随时接手。

- **NURBS 建模：** 一千多个命令，涵盖曲线、曲面、实体、网格和细分曲面，读写 3dm；命令行可以一次输入整行命令和选项。
- **实体编辑：** 推拉、移动、偏移面，相邻面自动接上；倒圆角和倒角（含变半径）、布尔、加厚、移除特征；在面上画形状直接切、加、分块。
- **节点式参数化建模：** 节点编辑器、子网、循环、JavaScript 和 Python 脚本节点，结果可以烘焙成普通物体；可以装原生节点包。
- **SDF 和雕刻：** 有符号距离场造型（平滑并、差、交）、体素、雕刻、重新布线；可以转成网格或曲面。
- **给 AI 用：** 内置 MCP 服务，AI 客户端可以读场景、按名字找面和边、执行命令、看截图、预演后再做；每一步在窗口里标为 [AI]、都能撤销；权限分三级，在“工具 > MCP 权限”里设。
- **建筑：** 从体块生成建筑（含曲面和非正交形体）、切楼层、实时面积和明细表、门窗构件库、建筑风格和设计手法库、结构选型建议、日照和风的快速分析与图解。
- **做得出来的曲面：** 曲面上等距分点、分格（EqualDistance）；弹性膜结构，锚点和网格随时能改（Membrane）；曲面拆成少数几种平板，带龙骨、盖缝条和封边（FlatPanels）。
- **规则几何和首饰：** 尺规作图的花窗格、拱和线脚、比例分析、形式语法；首饰的戒圈、宝石镶口和生产检查。
- **修改器和导出：** 物体的修改器堆栈、参考副本；导出 glTF 和 USD；导入 DXF（装了转换器时也能打开 DWG）。
- **界面：** 中文和英文界面，自己的图标；“帮助 > 关于”里有版本、许可证和第三方库；“帮助”菜单里可以检查新版本。

### English

The first public release: 3D modeling made for AI, with a person watching in the window and free to take over at any time.

- **NURBS modeling:** over a thousand commands for curves, surfaces, solids, meshes and subdivision surfaces, reading and
  writing 3dm; a whole command line with its options can be typed at once.
- **Solid editing:** push, move and offset faces with their neighbours following; fillets and chamfers (variable
  radius too), Booleans, thicken, remove feature; shapes drawn on a face cut, add or split directly.
- **Node-based parametric modeling:** a node editor with subnets, loops, and JavaScript and Python script nodes; results
  bake into ordinary objects; native node packs can be installed.
- **SDF and sculpting:** signed distance field modeling (smooth union, difference, intersection), voxels, sculpting and
  remeshing, convertible to meshes or surfaces.
- **For AI:** a built-in MCP server: AI clients read the scene, find faces and edges by name, run commands, look at
  screenshots and preview before they act; every step is marked [AI] in the window and can be undone; three permission
  levels, set in Tools > MCP Permissions.
- **Architecture:** buildings from masses (curved and non-orthogonal ones too), floors cut from the form, live areas and
  schedules, a library of doors, windows and components, architectural styles and design moves, structural system
  suggestions, quick sun and wind analysis with diagrams.
- **Surfaces that can be built:** points and cells at even distances along a surface (EqualDistance); an elastic membrane
  whose anchors and mesh stay editable (Membrane); a surface covered with flat panels of a few shapes, with their frame,
  cover strips and closed edges (FlatPanels).
- **Rule-based geometry and jewelry:** compass-and-ruler tracery, arches and mouldings, proportion analysis, shape
  grammars; ring sizes, gem settings and production checks for jewelry.
- **Modifiers and exchange:** a modifier stack on any object, reference copies; glTF and USD export; DXF import (and
  DWG, when a converter is installed).
- **Interface:** Chinese and English, with its own icons; Help > About shows the version, the licence and the
  third-party libraries, and the Help menu checks for new versions.
