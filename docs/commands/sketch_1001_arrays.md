# Sketch 建筑工具之三——阵列（沿线、矩形、环形）

> 内部 ID：`SketchLinearArray`、`SketchRectArray`、`SketchPolarArray`
> 入口：顶部 Sketch 菜单 → Arrays 子菜单；Sketch 工具栏的 Arrays 按钮（弹出一排）；命令行

## 流程

```text
SketchLinearArray  先选物体（群组、组件、任何物体）→ 点路径（Sketch 的边 / 一串线、或曲线）→ 选项 → 回车
                   Mode=Count：Count 个；Arrange=Ends（两端都放）| Middles（每段中间放）
                   Mode=Distance：每隔 Distance；From=Start | Middle | MiddleSpaced
                   Mode=MaxLength：平均分，间距不超过 MaxLength
                   Horizontal=Yes：距离按水平投影量（坡道上的栏杆）
                   物体按“路径起点 → 每个位置”平移复制（原物体就是第一个，不重复放）
SketchRectArray    先选物体 → 点基点 → 点列的方向（回车 = 作业平面 X）→ Columns、ColumnDistance、Rows、RowDistance → 回车
                   行的方向在作业平面里和列垂直
SketchPolarArray   先选物体 → 点中心（轴是作业平面的法线；点第二点可以另定轴）→ Angle（总角度，360 = 一整圈）、Count、Rise（沿轴总共升多高）→ 回车
```

| 情况 | 行为 |
|---|---|
| 预览 | 选项改了就重画所有复制品的线框 |
| 复制出来的 | 和原物体同一图层；组件复制出来还是同一个组件（块的实例） |
| 撤销 | 一次撤销去掉所有复制品 |
