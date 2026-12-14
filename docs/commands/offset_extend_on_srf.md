# OffsetCrvOnSrf（在曲面上偏移曲线）和 ExtendCrvOnSrf（在曲面上延伸曲线）

> 内部 ID：`curve.offset_crv_on_srf`、`curve.extend_crv_on_srf`
> 入口：Curve > Offset > Offset Curve on Surface；Curve > Extend Curve > Curve on Surface；工具栏里原有的位置；命令行

## 流程

```text
OffsetCrvOnSrf
  选曲面上的曲线（或曲面的边）
  选曲面
  距离 <1>  ( ThroughPoint  BothSides=No  FlipDirection )   预览箭头指向偏移的一侧
  → 曲面上的新曲线

ExtendCrvOnSrf
  选曲面上的曲线（点在要延伸的那一头附近）
  选曲面
  → 曲线顺着曲面延到曲面边上
```

| 情况 | 行为 |
|---|---|
| 怎么偏 | 沿曲线取点，在每点处沿“曲面上与曲线垂直”的方向，走曲面上的距离（测地线）到新点；新点在 UV 里拟合成曲线（误差在公差内） |
| 碰到曲面边 | 超出边的部分去掉；整条都出去了就说明 |
| ThroughPoint | 点曲面上一点，偏到过它 |
| BothSides | 两边各一条 |
| 延伸 | 按曲线在端点处的走向（UV 里的方向和曲率）一直延到曲面边；结果和原曲线合成一条 |
| 曲线不在面上 | 离面超过公差时说明“先用 Pull” |
| 撤销 | 一步 |
