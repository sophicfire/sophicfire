# CPlane（设置构造平面）

> 内部 ID：`view.cplane`、`view.cplane.*`、`view.cplane_top`、`cplane.undo_cplane`、`cplane.redo_cplane`
> 入口：CPlanes 标签整排按钮；Standard 标签的 CPlane 按钮（子工具栏）；命令行

## 流程

```text
CPlane（只作用于当前视口）
  命令行：原点（点一下 = 把构造平面平移到这里，方向不变）
  选项：
    World     → Top / Bottom / Front / Back / Right / Left（回到世界平面）
    3Point    → 原点、x 轴方向上一点、平面上一点
    XAxis     → 原点、x 轴方向上一点（z 保持和原来尽量一致）
    ZAxis     → 原点、z 轴方向上一点
    Elevation → 沿 z 输入或点一个高度
    Rotate    → 绕 x、y 或 z 轴转多少度
    Object    → 选一条平面曲线或一个平面（面）：构造平面放到它的平面上
    Surface   → 在曲面上点一下：原点在那一点，z 是曲面法线，x 沿曲面 u 方向
    Curve     → 在曲线上点一下：原点在那一点，z 沿曲线切线（垂直于曲线的平面）
    Vertical  → 原点、x 轴方向上一点：竖直的构造平面
    View      → 正对当前视图（z 指向观察者）
    Undo / Redo → 构造平面的上一个 / 下一个（每个视口各记各的）

CPlaneTop / Front / Right / Back / Left / Bottom：直接回到对应的世界平面
UndoCPlaneChange / RedoCPlaneChange：同 Undo / Redo 选项
```

| 情况 | 行为 |
|---|---|
| 作用范围 | 只改当前视口；其他视口不变 |
| 显示 | 网格、红绿轴跟着新构造平面画；坐标读数按新构造平面 |
| 之后画东西 | 点、矩形、圆、文字、尺寸等都在新构造平面上 |
| 平行视口（Top 等）改了构造平面 | 视图方向不变（像 Rhino 一样，相机不跟着转），网格看起来是斜的 |
| 撤销 | 构造平面的变化不进模型的撤销（不改模型），用 Undo/Redo 选项或 UndoCPlaneChange 退回 |
| Auto CPlane | 和现在一样；CPlane 设的平面是它不在时的基础平面 |
