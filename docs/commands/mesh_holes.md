# FillMeshHole、FillMeshHoles、DupMeshHoleBoundary（补网格的洞、取洞的边界）

> 内部 ID：`mesh.fill_mesh_hole`、`mesh.fill_mesh_holes`、`mesh.dup_mesh_hole_boundary`
> 入口：Mesh > Mesh Repair Tools；Mesh Tools 标签对应按钮（布局原有的位置）；命令行同名

## 流程

```text
FillMeshHole
  点网格上某个洞的边（点在洞口的边上）
  → 那个洞补上，网格原地替换
FillMeshHoles
  选网格，回车 → 所有的洞都补上：“Filled 3 holes.”
DupMeshHoleBoundary
  选网格，回车（或点某个洞口的边）→ 每个洞口一条闭合多段线，选中
```

| 情况 | 行为 |
|---|---|
| 什么是洞 | 只属于一个面的边（裸边）首尾相连成的闭合环 |
| 怎么补 | 沿洞口一圈的点，向内切成三角形（耳切法，按洞口的大致平面投影来切）；新面和周围同向；补后重算法线 |
| 不平的洞 | 同样补；投影后自交的洞（很扭的）切不开时跳过并说一声 |
| 开放网格的外边界 | 最长（或包围最大）的那一圈视为“外边界”而不是洞：FillMeshHoles 默认不补它（选项 FillOuter=No）；网格本来近乎闭合时没有外边界 |
| 结果 | 原物体原地替换，一步撤销；补上的面数、剩下的洞数在命令行说明 |
