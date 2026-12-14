# FitCrv、Fair（按公差重新拟合曲线；把曲线顺一顺）

> 内部 ID：`curve.fit_crv`、`curve.fair`
> 入口：Curve > Curve Edit Tools > Refit to Tolerance、Fair；Curve Tools 弹出栏（顶部标签和左侧栏）的 Refit curve to tolerance、Fair 按钮（布局原有的位置）；命令行 `FitCrv`、`Fair`

## 流程

### FitCrv

```text
FitCrv
  选曲线（可以先选），回车
  → 预览拟合后的曲线和控制点，命令行：“3 curves: 214 control points → 38 (largest deviation 0.0009).”
    选项：Tolerance=0.001（文档公差）  Degree=3  DeleteInput=Yes
  回车：替换（或另加），一步撤销
```

### Fair

```text
Fair
  选曲线，回车
  → 预览顺过以后的曲线（和曲率梳，原来的灰、新的蓝），命令行：“Curvature now changes direction 2 times (was 11); moved at most 0.008.”
    选项：Tolerance=0.01（最多挪多远）  KeepEnds=Tangency  DeleteInput=Yes
  回车：替换，一步撤销
```

| 情况 | 行为 |
|---|---|
| FitCrv 用多少点 | 从最少（次数 + 1）开始，拟合后量离原曲线的最远距离，超了就加点（先翻倍找到够的，再对半找最少的），所以结果是“够用的最少” |
| FitCrv 的节点 | 均匀分布（和 Rebuild 一样），控制点多的地方不会扎堆 |
| 尖角 | 两个命令都先在尖角处分段，各段分别处理再接起来，角保留在原处 |
| 两端 | FitCrv：端点不动；Fair：端点不动，KeepEnds=Tangency 时两端的方向也不动（Curvature 时连曲率也不动），这样和相邻的曲线、曲面的连续性不受影响 |
| Fair 怎么顺 | 控制点按“曲率变化尽量小”去挪（相邻控制点的三阶差分越小越顺），同时每一点离原曲线不超过 Tolerance；超了就少挪一点 |
| Fair 的点数 | 不变（只挪点不加点）；点太少（< 6）时说一声，不做 |
| 闭合曲线 | 都可以，结果仍闭合；光顺闭合的（周期曲线）结果也是周期的 |
| 直线、圆弧 | FitCrv 换成同样形状的 NURBS 没有意义，跳过并说明；Fair 也跳过 |
| 撤销 | 一步 |
