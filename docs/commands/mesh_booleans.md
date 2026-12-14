# 网格布尔（MeshBooleanUnion、Difference、Intersection、Split）

> 内部 ID：`mesh.mesh_boolean_union`、`mesh.mesh_boolean_difference`、`mesh.mesh_boolean_intersection`、`mesh.mesh_boolean_split`
> 入口：Mesh > Boolean；Mesh Booleans、Mesh Tools 工具栏；命令行

## 流程

```text
MeshBooleanDifference    选要保留的网格，回车；选要减去的，回车 ( DeleteInput=Yes )
MeshBooleanIntersection  选第一组，回车；选第二组，回车
MeshBooleanSplit         选要切的网格，回车；选用来切的网格，回车 → 里外几块
```

| 情况 | 行为 |
|---|---|
| 做法 | 求交线，沿交线把两边的三角形切开（交线成为两边共有的边），每块按在另一个网格里面还是外面取舍，焊在一起 |
| 精确 | 求交和判断里外用精确的几何判断（不会因为浮点误差漏判），共面重叠的面单独处理 |
| 输入要求 | 要闭合（有里外）的网格；不闭合的说明哪一个有几个洞，不做（Split 除外：切的那个可以是开的） |
| 结果 | 闭合、法线朝外、相同位置焊接；原来的锐边保持锐边（交线处是锐边） |
| 没有相交 | Union：合成一个网格（不连）；Difference：不变并说明 |
| 撤销 | 一步 |
