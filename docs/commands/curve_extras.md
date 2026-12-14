# Crv2View、ArcBlend、ContinueCurve、OffsetNormal

> 内部 ID：`curve.crv2_view`、`curve.arc_blend`、`curve.continue_curve`、`curve.offset_normal`
> 入口：Curve > Curve From 2 Views；Curve > Free-Form > Continue Control Point Curve；Curve > Offset > Offset Normal to Surface；Curve Tools 工具栏；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| Crv2View | 选两条曲线（在不同视图里画的，各自所在平面不平行）：每条沿自己视图的方向拉成柱面，两柱面的交线就是结果；两条覆盖的范围不一样时取共同的部分 |
| ArcBlend | 点两条曲线靠近要接的那头：两段相切的圆弧把它们接起来；拖动控制两段弧的比例（Ratio）；选项 Join |
| ContinueCurve | 选控制点曲线，点靠近要接的那头：接着那头加控制点（和画 Curve 一样，阶数不变），回车结束 |
| OffsetNormal | 选曲面上的曲线，选曲面，给距离 <1>：每点沿曲面在那里的法线挪这个距离，拟合成新曲线；选项 Loft（同时做原曲线和新曲线之间的直纹面） |

| 情况 | 行为 |
|---|---|
| Crv2View 的视图 | 按每条曲线所在的平面（它的构造平面）决定拉伸方向；两条在同一平面上时说明 |
| 精度 | 结果在公差内（拟合，不是插值所有交点） |
| 撤销 | 一步 |
