# 工具栏变体（二）：Conic 的切线方式、沿曲线拉伸的 SubCurve

> 内部 ID：`curve.conic.perpendicular`、`curve.conic.tangent_at_start`、`curve.conic.tangent_at_start_and_end`、`surface.extrude_crv_along_crv.sub_curve`、`solid.extrude_srf_along_crv.sub_curve`
> 入口：Conic 按钮左键/右键变体；ExtrudeCrvAlongCrv、ExtrudeSrfAlongCrv 按钮右键（布局原有的位置）

## 流程

```text
Conic 右键（Perpendicular）
  选一条曲线、在它上面点起点（起点处 Conic 与曲线垂直）
  终点、rho（同 Conic）
Conic 左键（Tangent at start）
  选一条曲线、点起点（起点处与曲线相切）；终点；rho
Conic 右键二（Tangent at start and end）
  起点在第一条曲线上（相切）、终点在第二条曲线上（相切）；rho → 两端都相切
ExtrudeCrvAlongCrv 右键（SubCurve）/ ExtrudeSrfAlongCrv 右键（SubCurve）
  选要拉伸的；选路径曲线；在路径上点起点、终点 → 只沿这一段
```

| 情况 | 行为 |
|---|---|
| Conic 切线方式 | 用曲线在起点（终点）处的切线（或在平面内与之垂直的方向）代替 Conic 的“切线交点”这一步：切线交点由两条切线求出；两条切线不相交（平行或异面）时说明 |
| 平面 | Conic 在起点、终点和切线所在的平面里；三者不共面（两端相切且异面）时说明 |
| SubCurve | 路径上两点之间的那段（闭合路径取较短那段，Shift… 不做）作为路径，其余同普通沿曲线拉伸 |
| 命令行 | Conic 加 Perpendicular、Tangent 选项；两个拉伸命令加 SubCurve 选项 |
| 撤销 | 一步 |
