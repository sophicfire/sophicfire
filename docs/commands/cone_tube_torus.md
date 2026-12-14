# Cone、TruncatedCone、Tube、Torus（圆形实体补齐）

> 内部 ID：`solid.cone`、`solid.truncated_cone`、`solid.tube`、`solid.torus`
> 入口：左侧栏 Solid 弹出工具栏（Box、Sphere、Cylinder 旁边）；Solid 菜单；命令行

## 流程

```text
Cone
  底面圆心（选项：2Point、3Point、Vertical）
  半径（选项：Diameter）
  顶点高度
    → 封闭实体：一张侧面 + 一个圆形底面

TruncatedCone
  底面圆心（同上）
  底面半径（选项：Diameter）
  高度（选项：BothSides=No）
  顶面半径（选项：Diameter）
    → 封闭实体：一张侧面 + 两个圆形端面

Tube
  底面圆心（同上）
  第一个半径（选项：Diameter）
  第二个半径（选项：Diameter）
  高度（选项：BothSides=No）
    → 封闭实体：内外两张侧面 + 两个环形端面

Torus
  中心（选项：2Point、3Point、Vertical）
  大半径（中心到管子中心线，选项：Diameter）
  管半径（选项：Diameter）
    → 封闭实体：一张两个方向都闭合的曲面
```

| 情况 | 行为 |
|---|---|
| 高度方向 | 垂直于底面；光标或负数在底面下方就往下；Cone 的顶点也一样 |
| 预览 | 底面圆、再加上跟着光标变化的实体轮廓线 |
| Tube 两个半径 | 先大后小、先小后大都行，大的是外壁 |
| 半径、高度为 0 | 拒绝，继续等 |
| Tube 两个半径相等 | 拒绝，提示“内外半径不能相同” |
| TruncatedCone 顶面半径等于底面半径 | 允许，就是圆柱（结果和 Cylinder 同样结构） |
| TruncatedCone 顶面半径为 0 | 拒绝，提示用 Cone |
| Torus 管半径 ≥ 大半径 | 拒绝，提示“管半径要小于大半径”（否则圆环会自己穿过自己） |
| 放置 | 当前图层；生成后被选中 |
| Esc | 取消，不生成对象 |
| 撤销 | 一步撤销 |
