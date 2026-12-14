# Sketch 建筑工具之二——画和改（沿路径拉伸、斜拉伸、移动点、倒圆角、倒角、延伸、偏移边、水平分割、斜边、旋转成面）

> 内部 ID：`SketchExtrudeAlong`、`SketchExtrudeTaper`、`SketchMoveVertex`、`SketchFillet`、`SketchChamfer`、`SketchExtend`、`SketchOffsetEdge`、`SketchSliceFaces`、`SketchSlopeEdges`、`SketchRevolve`
> 入口：顶部 Sketch 菜单 → Draw 和 Edit 两个子菜单；Sketch 工具栏的 Draw、Edit 按钮（弹出一排）；命令行

## 流程

```text
SketchExtrudeAlong  点截面（一个面）→ 点路径（一条边、一串单独的线、或一条多段线）→ 截面不转，沿路径平移着扫过去：每段一个斜棱柱，连成一体
SketchExtrudeTaper  点一个面 → Height（高）、Angle（每边往里收的角度，负数往外放）或 Inset（顶面每边往里收多少）→ 回车 → 一个台体；面在实体上时就长在实体上
SketchMoveVertex    点一个点 → 点目标（或打数字 = 沿光标方向的距离）→ 只动这个点，连着的面跟着变，不平的折开
SketchFillet        点一个角（两条边交的点）→ Radius、Segments → 回车：角变成圆弧（弧的线记成一段弧，推拉后侧面光滑）
SketchChamfer       同上，Distance1、Distance2 → 角切成一条斜线
SketchExtend        点一条线靠近要延伸的那一头 → 沿这条线的方向延伸到第一个碰到的边或面（碰不到就打长度）
SketchOffsetEdge    点一条边（单独的线 → 连着的那一串；面的边 → 只这一条）→ 移鼠标定哪一边或打距离 → 在边所在的平面里画一串平行的新线（转角斜接）
SketchSliceFaces    点一个面（或先选物体 = 全部面）→ Spacing（层距）、Start（第一条的高度，默认最低点往上一个层距）→ 回车：每隔一个层距画一条水平线，把面切开
SketchSlopeEdges    点一条水平的边（点在低的那一头）→ Angle（坡度角）或 Gradient（1 比 n）或 Rise（总高）→ Mode=Move（把另一头抬上去，连着的面跟着变）| Draw（另画一条斜线）
SketchRevolve       点截面（一个面，或一串线 / 多段线）→ 点轴（一条边，或两点）→ Angle（默认 360）、Segments（默认 24）、Scale（横向缩放，1 = 圆，<1 椭圆）→ 回车
```

| 情况 | 行为 |
|---|---|
| 倒圆角、倒角的角在立体的棱上 | 不做，提示“先在截面上倒，再推拉”（Sketch 只有平面面，立体棱的圆角用 SketchToPolysurface 后 FilletEdge） |
| 旋转成的面 | 沿旋转方向相邻两块之间的线设为光滑（看起来是一张光滑面），截面的折角留着 |
| 撤销 | 每个命令一步 |
