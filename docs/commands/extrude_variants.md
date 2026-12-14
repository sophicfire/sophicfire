# 挤出的三种变化（到点、带斜度、沿曲线；曲线和曲面各一套）

> 内部 ID：`surface.extrude_crv_to_point`、`surface.extrude_crv_tapered`、`surface.extrude_crv_along_crv`、`solid.extrude_srf_to_point`、`solid.extrude_srf_tapered`、`solid.extrude_srf_along_crv`、`surface.extrude_crv_along_crv.sub_curve`
> 入口：Surface Tools 标签 Extrude 子工具栏、Solid Tools 标签 ExtrudeSrf 子工具栏的这几个按钮；Surface / Solid 菜单；命令行

## 各个命令

```text
ExtrudeCrvToPoint / ExtrudeSrfToPoint
  选曲线（或平面曲面、实体的面），回车
  点一个点 → 每一点都直线连到这个点：曲线成锥面，曲面成锥体 / 棱锥

ExtrudeCrvTapered / ExtrudeSrfTapered
  选曲线（或曲面），回车
  挤出距离（和 ExtrudeCrv 一样：输数字或点一下）
    命令行选项：DraftAngle（斜度，默认 5°；正数往里收，上面小；负数往外张）
                Corners=Sharp（转角保持尖角）
                Direction、BothSides、Solid（和 ExtrudeCrv 一样）
  → 顶面轮廓是底面轮廓在自己的平面里往里收（或往外放）距离 × tan(斜度)

ExtrudeCrvAlongCrv / ExtrudeSrfAlongCrv
  选曲线（或曲面），回车
  选路径曲线（点在靠近起点的那一端）
  → 轮廓不转动，只是平移着沿路径走一遍
```

| 情况 | 行为 |
|---|---|
| 曲面版本 | 默认 Solid=Yes：加上顶和底，成为封闭实体（到点时只有底，尖顶本身就封住了） |
| 曲线版本 | 默认 Solid=No；闭合平面曲线可以选 Solid=Yes 封口 |
| 带斜度的曲线 | 必须是平面曲线（斜度在它的平面里算）；不是就提示 |
| 斜度太大，顶面轮廓收没了或自交 | 拒绝，提示 |
| 到点：点落在曲线的平面上 | 拒绝（会压成一片平的），提示 |
| 多段线、多段曲线 | 每段一片曲面，接成一个多重曲面 |
| 撤销 | 一步撤销 |
| 预览 | 移动光标时实时显示结果的边线 |
