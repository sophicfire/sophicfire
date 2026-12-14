# ExtrudeSrf face ToBoundary（把面挤出到一个边界面）

> 内部 ID：`solid.extrude_srf.face_to_boundary`、`ExtrudeSrf`、`face ToBoundary`
> 入口：顶部 Solid Tools 标签“Extrude face to a boundary”按钮；左边工具栏里布局原有的位置；命令行

## 流程

```text
ExtrudeSrf face ToBoundary（Solid Tools 按钮）
  在多重曲面上点要挤的面（可以点几个，再点一次取消），回车
  选边界：一个曲面、多重曲面或实体
  → 每个面沿自己的法线方向长出去，碰到边界为止；结果是单独的新实体，顶面贴着边界的形状
```

| 情况 | 行为 |
|---|---|
| 方向 | 面的法线朝外的那一边；如果边界在面的背后，就往背后长 |
| 边界只盖住面的一部分 | 不做，提示“边界没有完全挡住这个面” |
| 边界和面相交（穿过面） | 不做，提示 |
| 几个面 | 各长各的，各成一个实体 |
| 原物体 | 不变（和点面挤出一样，要合在一起再用 BooleanUnion） |
| 撤销 | 一步撤销 |
