# 补面、覆盖面、高度场、曲面过渡（Patch、Drape、Heightfield、TweenSurfaces、SrfPtGrid、DevLoft）

> 内部 ID：`surface.patch`、`surface.drape`、`surface.heightfield`、`surface.tween_surfaces`、`surface.srf_pt_grid`、`surface.dev_loft`
> 命令：`Patch`、`Drape`、`Heightfield`、`TweenSurfaces`、`SrfPtGrid`、`DevLoft`
> 入口：Surface 菜单；Surface 标签；命令行

## 流程

```text
Patch          选曲线、点、面的边（外圈 + 里面的线和点）→ 选项：USpans、VSpans（默认 10）、Stiffness（硬度，默认 1）、
               AdjustTangency（贴着边的面切线连续）、AutoTrim（按外圈修剪）→ 回车（选项改了预览跟着变）
Drape          在一个视图里拉一个矩形 → 选项 Spacing（采样点的间距）、AutoSpacing → 在那个视图的方向上，往下“落”到第一个
               碰到的物体，成一张面
Heightfield    选一张图片（png、jpg）→ 在 Top 里拉矩形 → 选项：Columns、Rows（采样点数）、Height（最高处的高度）、
               Output=Surface | Mesh → 回车：亮的地方高、暗的地方低
TweenSurfaces  选两张面 → Number（中间几张，默认 1）、Matching=None | Refit | SamplePoints → 回车
SrfPtGrid      输入列数、行数 → 依次点每个点（一行一行）→ 回车：一张通过（或以它们为控制点，选项 Through=Yes/No）的面
DevLoft        选两条曲线（开放的或闭合的）→ 回车：两条线之间的直纹面，母线方向让它可展开；画出母线，可拖动调整
```

| 情况 | 行为 |
|---|---|
| Patch 只有点 | 用点的范围做一张面 |
| Drape 下面什么也没碰到 | 那一块落在矩形所在的平面上 |
| DevLoft 两条线不能形成可展开面 | 尽量接近，报告最大的“不可展开”偏差 |
| 撤销 | 每个命令一步 |
