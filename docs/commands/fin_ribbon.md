# Fin、Ribbon（沿曲线长出一条“带子”曲面）

> 内部 ID：`surface.fin`、`surface.ribbon`
> 入口：Surface > Extrude Curve 子菜单的 Normal to Surface、Ribbon；Extrude 弹出栏的 Fin、Ribbon 按钮（布局原有的位置）；命令行 `Fin`、`Ribbon`

## 流程

### Fin

```text
Fin
  选曲线（曲面上的曲线、曲面的边都可以）
  选曲线所在的曲面（是曲面的边时自动用那个面，不问）
    选项：BothSides=No  Flip=No（朝曲面另一侧）
  → 一张沿曲线、在每一点都垂直于曲面的带状曲面
```

### Ribbon

```text
Ribbon
  选平面曲线（开放、闭合、多段线都可以）
  点在哪一侧 / 输入距离（和 Offset 一样）
    选项：Distance  Corner=Sharp（Sharp / Round）
  → 曲线和它的偏移线之间的平面带：多段线每一段一张面，接成一个多重曲面
```

| 情况 | 行为 |
|---|---|
| Fin 的法线朝哪边 | 曲面在那一点朝外的一侧（面的方向）；Flip 反过来；BothSides 两边各一段，接成一张 |
| Fin 的精度 | 沿曲线取点，每点沿法线挪出“距离”，过这些点拟合出外边缘；不够准（离精确的点超过公差）就加点 |
| Fin 的曲线不在曲面上 | 用曲线上每一点离曲面最近处的法线（离得远时说一声） |
| Ribbon 的偏移 | 和 Offset 命令完全一样（同一个函数），所以尖角、圆角、自交的处理也一样 |
| Ribbon 的面 | 原曲线的每一段和偏移线对应的那一段之间一张直纹面（两条都是直线时就是一个平面四边形），各段接成一个多重曲面；闭合曲线得到一个环 |
| Ribbon 曲线不在一个平面里 | 不接受（Offset 也不接受） |
| 撤销 | 一步 |
