# Curvature、Radius、Diameter（量一点上的弯曲程度）

> 内部 ID：`analyze.curvature`、`analyze.radius`、`analyze.diameter`
> 入口：Analyze 菜单；左边工具栏里布局原有的位置（Analyze 弹出栏）；命令行

## 流程

### Radius、Diameter（曲线）

```text
Radius（或 Diameter）
  点一条曲线（或曲面的边）
  → 圆、圆弧（包括多段线里的一段圆弧）：直接说它的半径（直径）
      “Radius = 2.500 mm”
  → 其他曲线：点到的那一点的曲率半径，并说明这只是这一点的
      “Radius = 12.37 mm at the picked point (not an arc: the curvature radius there).”
    那一点的曲率圆画出来；直线说 “The curve is straight there.”
  命令行接着让你点下一条，回车或 Esc 结束
```

### Curvature（曲线或曲面上的一点）

```text
Curvature
  点曲线：和 Radius 一样，另外说曲率圆的圆心
    “Radius = 12.37 mm  Center = 3.10, 4.20, 0  Curvature = 0.0808”
  点曲面（或多重曲面的一个面）：那一点
    “Max radius = 8.00 mm  Min radius = 5.00 mm  Gaussian = 0.025  Mean = 0.1625”
    两个方向的曲率圆画出来（弯得最厉害的那个一种颜色，最平的另一种），加上那一点的法线
  鼠标移动时跟着更新显示（数字在状态栏），点一下把那一点的结果写进命令行
  回车或 Esc 结束
```

| 情况 | 行为 |
|---|---|
| 圆弧的判断 | 曲线在公差内就是一段圆（包括画成 NURBS 的圆），算“是圆弧”，说圆弧的半径，不说“这一点” |
| 多段线 / 多重曲线 | 用点到的那一段 |
| 直的、平的 | 曲线：“straight there”；曲面一个方向平：那个方向说 “flat”，不画那个圆 |
| 极点、退化的点 | 说 “The surface is degenerate there.” |
| 单位 | 半径、圆心用文档单位；曲率（1/半径）不带单位 |
| 撤销 | 不改物体，不进撤销记录 |
