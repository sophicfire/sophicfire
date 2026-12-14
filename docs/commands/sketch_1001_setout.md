# Sketch 建筑工具之一——定位（面上定点、等分、对齐、垂线、指定平面画面、最佳拟合面）

> 内部 ID：`SketchPointOnFace`、`SketchDivide`、`SketchAlign`、`SketchPerpLine`、`SketchFaceOnPlane`、`SketchBestFitFace`
> 入口：顶部 Sketch 菜单 → Setting Out 子菜单；Sketch 工具栏的 Setting Out 按钮（弹出一排）；命令行

## 流程

```text
SketchPointOnFace  点一个面 → 点一个参考点（端点、中点都能吸）→ 打 “横,竖”（沿面的水平方向和面内向上的方向量）或直接点 → 面上放一个点物体；可一直放，回车结束
SketchDivide       点一条 Sketch 边 → 选项定怎么分 → 回车：边在这些位置断开（成了几段），Points=Yes 时每个位置再放一个点物体
                   Mode=Count：分成 Count 段；Arrange=Ends（点在两端和分界处）| Middles（点在每段中间）
                   Mode=Distance：每段 Distance 长；From=Start（从起点量）| Middle（中点上放一个，向两边量）| MiddleSpaced（中点两边各半段）
                   Mode=MaxLength：平均分，每段不超过 MaxLength
SketchAlign        先选物体 → 点三个源点（原点、方向、平面）→ 点三个目标点 → 物体整个搬过去贴好（只转、只移，不缩放）
SketchPerpLine     点一个面上的点 → 打长度或点高度 → 从这点沿面的法线画一条线（并进这个 Sketch 物体）
SketchFaceOnPlane  点三个点定一个平面 → 一点一点画（点都投到这个平面上）→ 回车或回到起点 → 一个面
SketchBestFitFace  一点一点点（吸附已有的点）→ 回车 → 按这些点求一个最贴合的平面，点投上去，按点的顺序围成一个面；命令行报告最大偏差
```

| 情况 | 行为 |
|---|---|
| 新面画在空地上 | 新建一个 Sketch 物体；碰到已有的（不是群组的）Sketch 物体就并进去 |
| 撤销 | 每个命令一步 |
