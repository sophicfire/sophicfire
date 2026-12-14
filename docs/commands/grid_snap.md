# 网格和锁格点（Grid、GridOptions、SnapSize、Grid Snap 开关、Ortho、OrthoAngle、旋转视图的步长、视口属性）

> 内部 ID：`view.grid`、`view.grid_options`、`view.snap_size`、`view.ortho`、`view.ortho_angle`、`view.setrotateincrement`、`view.viewport_properties`
> 命令：`Grid`、`GridOptions`、`SnapSize`、`Ortho`、`OrthoAngle`、`SetRotateIncrement`、`ViewportProperties`
> 入口：View 菜单；状态栏的“锁定格点”“正交”；视口标题的下拉菜单 → Viewport Properties；命令行

## 流程

```text
Grid / GridOptions   当前视口的网格：ShowGrid=Yes|No、ShowAxes=Yes|No（构造平面的红绿轴）、ShowWorldAxes=Yes|No（左下角的世界坐标轴图标，58F）、Spacing=1（每格）、MajorEvery=10（几格一条粗线）、
                     Extents=100（从中心往外画多远）、SnapSpacing=1（锁格点的步长，默认跟 Spacing 一样）；
                     Apply=Current|All（只改当前视口还是所有视口）
SnapSize             只改锁格点的步长（同上的 SnapSpacing）
Grid Snap 开关       状态栏“锁定格点”：开的时候，鼠标点的点跳到工作平面上最近的格点（步长 SnapSpacing）；F9 / 命令 Snap 切换
Ortho                切换正交（和状态栏“正交”同一个开关）；F8
OrthoAngle           正交的角度步长：90（默认）、45、30、15 或任意；开正交时点沿这个角度的倍数走
SetRotateIncrement   方向键转透视视图时每按一下转多少度（默认 15°）
ViewportProperties   视口属性窗口：标题、宽高（只读）、投影（平行 / 透视）、镜头焦距、相机和目标点、网格的几项（同 GridOptions）
```

| 情况 | 行为 |
|---|---|
| 网格设置存在哪 | 每个视口自己的（跟视口一起存进 3dm，Rhino 读得到同样的网格设置）；新文件用模板的设置 |
| 锁格点和物件锁点同时开 | 物件锁点优先（光标附近有锁点就用锁点，没有才跳格点），和现在的物件锁点一样有标记 |
| 锁格点和正交同时开 | 先按正交定方向，再在这个方向上按格距跳 |
| 拖动倒角、Gumball 拖动的数值 | 锁格点开着时按 SnapSpacing 跳档；关着时按现在的规则（倒角 0.1，Gumball 不跳） |
| 图纸页（Layout）里 | 页面上没有网格，锁格点按页面的单位（mm）跳，步长单独设 |
| 撤销 | 网格设置的改动和视图改动一样，不进撤销 |
