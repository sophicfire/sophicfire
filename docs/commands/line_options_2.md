# Line 的选项（二）Perpendicular、Tangent

> 内部 ID：`curve.line`、`.perpendicular_from_curve`、`.perpendicular_from`、`.perpendicular_to`、`.perpendicular_to_2_curves`、`.perpendicular_2_curves`、`.tangent_from_curve`、`.tangent_from`、`.tangent_to_2_curves`、`.tangent_2_curves`、`.tangent_perpendicular`
> 入口：Curve > Line 子菜单；Lines 子工具栏（布局原有的位置）；Line 起点提示里的选项

## 流程

### Perpendicular From（从曲线上垂直拉出）

```text
Line PerpendicularFrom
  曲线上的一点（光标下的曲线）
  终点（锁在那一点的垂直方向上——在构造平面里垂直于切线；只定长度）
  → 垂直于曲线的一条线
```

### Perpendicular To（画到曲线的垂线）

```text
Line PerpendicularTo
  起点
  曲线（点在曲线上，取离起点最近的“垂足”：起点到曲线、在那里和曲线垂直的点）
  → 从起点到垂足的线
```

### Perpendicular, 2Curves（同时垂直于两条曲线）

```text
Line Perpendicular2Curves
  第一条曲线（点在大约的位置）
  第二条曲线（点在大约的位置）
  → 两头分别在两条曲线上、并且和两条都垂直的线（从点的地方附近找）
```

### Tangent From（从曲线上沿切线拉出）

```text
Line TangentFrom
  曲线上的一点
  终点（锁在切线方向上，只定长度）
```

### Tangent, 2Curves（同时和两条曲线相切：公切线）

```text
Line Tangent2Curves
  第一条曲线（点在大约的切点附近）
  第二条曲线（点在大约的切点附近）
  → 两头是两个切点的线（两个圆有四条公切线时，取离点的地方最近的那条）
```

### Tangent, Perpendicular（一头相切、一头垂直）

```text
Line TangentPerpendicular
  第一条曲线（相切的那条，点在大约的切点附近）
  第二条曲线（垂直的那条）
  → 和第一条相切、和第二条垂直的线
```

| 情况 | 行为 |
|---|---|
| 两条曲线的情况怎么找 | 从点的地方开始，用牛顿法同时解两头的条件；找不到时说 “No line is tangent (perpendicular) to both near where you picked: pick closer.” |
| 圆和圆弧 | 公切线、垂线有精确的公式，直接用（不靠迭代） |
| 点在曲线上的哪一段 | 多段线、多重曲线：点到的那一段 |
| 曲线不在构造平面里 | Perpendicular From 的“垂直”方向用曲线在那一点的法平面里、离构造平面法线最近的方向（平面曲线时就是平面里的垂线） |
| BothSides | 有终点的那几种（From）可以带 BothSides |
| 撤销 | 一条线一步 |
