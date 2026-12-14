# ClosestPt 的 Object 方式（两个物体之间最近的点）

> 内部 ID：`curve.closest_pt.object`
> 入口：Point 工具栏 ClosestPt 按钮（布局原有的位置）；命令行 `ClosestPt` 选项 `Object`

## 流程

```text
ClosestPt  （或按钮左键：直接进入 Object 方式）
  选物体，回车
  Object 方式：选另一个物体（参考物体）  CreatePoint=Yes  CreateLine=No
  → 每个选中的物体与参考物体之间最近的一对点：两点都放点（CreateLine=Yes 时再连一条线）
    命令行：“Closest distance 3.217 (between #12 and #15).”
```

| 情况 | 行为 |
|---|---|
| 支持的组合 | 曲线—曲线、曲线—曲面/多重曲面（含修剪）、曲面—曲面、点—任何、网格—任何（网格按它的三角形算） |
| 怎么找 | 先在两边粗取点找出最近的几对作为起点，再在两边同时局部求最近（交替投影直到不再变小）；最后取最小的一对 |
| 相交时 | 距离为 0，点放在一个交点处，命令行说“they touch / intersect” |
| 多个最近处（平行的两条线） | 给出其中一处，说明“the distance is the same along a stretch” |
| 撤销 | 一步 |
