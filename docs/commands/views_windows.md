# 视图里的图片、浮动视口、相机匹配；命令列表、帮助、宏、文件浏览、BoxEdit、网格修复（面板和窗口）

> 内部 ID：`view.background_bitmap`、`surface.picture`、`view.perspective_match`、`view.new_floating_viewport`、`view.export_bitmaps`、`view.zoom1_to1_calibrate`、`view.earth_anchor_point`、`view.commands`、`window.command_help`、`help.help`、`help.system_info`、`view.toolbar`、`window.show_toolbar`、`window.macros`、`window.macro_editor`、`window.file_explorer`、`window.box_edit`、`window.containers`、`window.mesh_repair`、`mesh.repair_tools`
> 命令：`BackgroundBitmap`、`Picture`、`PerspectiveMatch`、`NewFloatingViewport`、`ExportBitmaps`、`Zoom1To1Calibrate`、`EarthAnchorPoint`、`Commands`、`CommandHelp`、`Help`、`SystemInfo`、`Toolbar`、`ShowToolbar`、`Macros`、`MacroEditor`、`FileExplorer`、`BoxEdit`、`Containers`、`MeshRepair`、`RepairTools`
> 入口：View / Window / Help / Mesh 菜单；右侧面板栏；命令行

## 流程

```text
BackgroundBitmap  选项：Place / Remove / Hide / Show / Align / Grayscale
                  Place：选图片 → 平行视图里点两个角放在工作平面上（保持长宽比）；透视视图里直接铺满视口（不跟相机动）
                  Align：图上两点 → 模型里对应两点（移动、旋转、缩放）；Grayscale 切换灰度；每个视口一张，存进 3dm
Picture           选图片 → 工作平面上两个角（KeepAspect=Yes）→ 一张带图片的平面（模型里的物体，可以移动、旋转、缩放）
PerspectiveMatch  当前透视视口要有铺满的背景图（没有就先问图片）→ 反复：模型里的点（可以捕捉）→ 照片上同一个点
                  → 至少 4 对，Enter 算相机（位置、方向、焦距、滚转），报误差（像素）
NewFloatingViewport  Projection=Perspective|Top|Front|Right：一个独立窗口里的视口，可以拖到别的屏幕；关窗口就没了
ExportBitmaps     选文件夹 → 文件里用到的图片（Picture、背景图）复制过去，同名不覆盖
Zoom1To1Calibrate 屏幕上画一条 100 mm（按系统算）的线 → 用尺量了输入实际毫米数 → 以后 Zoom1To1 用这个比例；Reset 回系统值
EarthAnchorPoint  纬度、经度、海拔、模型基点（点选）、北方向 → 存进 3dm（Rhino 读同一个地方），Shadows 用它算太阳
Commands          面板：所有命令（名字、中文名、状态）+ 搜索框；双击运行
Help              有命令在跑：它的说明；没有：说明卡目录（可搜索）
SystemInfo        窗口：版本、Qt、openNURBS、OCCT、系统、显卡、屏幕、设置位置；可复制
Toolbar           窗口：工具栏标签页的列表，勾选显示 / 隐藏，记住
ShowToolbar       ShowToolbar <名字> [Show|Hide|Toggle]：切到 / 显示 / 隐藏一个标签页
Macros            面板：宏库（名字 + 宏文字），新建、改、删、运行；存在设置里
MacroEditor       面板：写一段宏（每行一个命令，和 ReadCommandFile 一样），Run 运行
FileExplorer      面板：文件夹树（从当前文件所在文件夹开始），双击 .3dm 打开，其他能导入的导入
BoxEdit           面板：选中物体的包围盒：位置 X/Y/Z、尺寸 X/Y/Z、按比例，Apply 一步撤销
Containers        窗口：右侧面板栏里各面板的按钮，勾选显示 / 隐藏，记住
MeshRepair        面板：选一个网格 → 检查（开放边、非流形边、退化面、重复面、不连通的块、法线不一致、无效）
RepairTools       → 每一项旁边一个按钮跑对应的已有命令（FillMeshHoles、UnifyMeshNormals、CullDegenerateMeshFaces、
                  ExtractDuplicateMeshFaces、SplitDisjointMesh、Weld、RebuildMeshNormals ...），修完再检查
```

| 情况 | 行为 |
|---|---|
| 图片找不到 | 背景图和 Picture 画成灰色方框加叉，命令行提示一次文件名 |
| 背景图 | 只在放它的那个视口；不参与捕捉、选择、导出；Hide 后还在，Show 回来 |
| Picture 撤销 | 一步；移动、缩放、旋转后图片跟着平面的四个角 |
| PerspectiveMatch | 少于 4 对不算；算出来误差大于 20 像素提示“点可能对错了”；相机锁定时不改 |
| 浮动视口 | 和主窗口的视口一样能选、画、捕捉；不存进文件 |
| BoxEdit | 没选东西时灰掉；尺寸 0 的方向（平的物体）不能改尺寸 |
| 网格修复 | 只看选中的第一个网格；修复命令照常有撤销 |
