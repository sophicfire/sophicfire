# ExtrudeSrf face AlongCurve（点一个面，沿曲线挤出）

> 内部 ID：`solid.extrude_srf.face_along_curve`、`ExtrudeSrf`、`face AlongCurve`
> 入口：顶部 Solid Tools 标签“Extrude face”按钮的右键；左边工具栏里布局原有的位置；命令行

## 流程

```text
ExtrudeSrf face AlongCurve（Solid Tools 按钮右键）
  在多重曲面上点要挤的面（可以点几个，再点一次取消），回车
  点路径曲线（点在靠近起点的那一端）
  → 每个面沿路径平移（从路径起点到终点那样走，面的方向不变），扫出一个新实体
```

| 情况 | 行为 |
|---|---|
| 结果 | 每个面一个单独的新实体，原物体不变（和点面挤出一样） |
| 路径方向 | 点路径时点在靠近哪一端，就从哪一端开始走（和 ExtrudeSrfAlongCrv 一样）；面跟着这段路径的形状走，和路径在哪儿无关 |
| 选项 | Solid=Yes（No：只要侧面），和 ExtrudeSrfAlongCrv 一样，记住 |
| 撤销 | 一步撤销 |
