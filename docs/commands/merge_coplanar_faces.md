# MergeAllCoplanarFaces（合并共面的面）

> 内部 ID：`solid.merge_all_coplanar_faces`
> 入口：Solid Tools 标签（右键）；PushPull 子工具栏；命令行 `MergeAllCoplanarFaces`

## 流程

```text
MergeAllCoplanarFaces
  选择多重曲面或实体（可先选），回车
    → 每个物体里，相邻且在同一平面上的面合成一个面
```

| 情况 | 行为 |
|---|---|
| 什么算“共面” | 都是平面，在同一个平面上（公差 0.001），法线朝同一侧，并且共用至少一条边 |
| 中间的边 | 去掉 |
| 边界上被分成几段的直线边 | 当那个点只连着这两段边时，合成一条边（叠放盒子的竖边不再断在中间） |
| 曲面（非平面）的面 | 不动 |
| 结果 | 仍是同一个物体（封闭实体仍封闭），图层、选中状态不变；一步撤销 |
