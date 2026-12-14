# ExtractPt、CrvStart、CrvEnd、ClosestPt（从物体取点）

> 内部 ID：`curve.extract_pt`、`curve.crv_start`、`curve.crv_end`、`curve.closest_pt`
> 入口：Curve > Point Object 子菜单；Point 工具栏对应按钮（布局原有的位置）；命令行同名

## 流程

```text
ExtractPt
  选物体（或已选中的控制点），回车 → 在每个控制点处放一个点物体（点云物体：每个点一个点物体）
CrvStart / CrvEnd
  选曲线，回车 → 每条曲线的起点 / 终点处一个点
ClosestPt
  选物体，回车
  基点（CreatePoint=Yes  CreateLine=No）
  → 每个物体上离基点最近处一个点（CreateLine=Yes 时再加一条从基点到它的线）
```

| 情况 | 行为 |
|---|---|
| ExtractPt 的“控制点” | 选的是控制点（PointsOn 打开时点选的那些）就只取它们；选的是物体就取它全部控制点（曲线、曲面、网格顶点、点云的点） |
| CrvStart/CrvEnd 对闭合曲线 | 起点终点在同一处，只放一个点 |
| ClosestPt 的物体 | 曲线、曲面/多重曲面（含修剪）、网格、点；每个物体一个最近点 |
| 新点的图层 | 放在当前图层（不是原物体的图层），选中新点 |
| 撤销 | 一步 |
