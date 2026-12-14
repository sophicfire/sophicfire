# Ellipse（椭圆）

> 内部 ID：`curve.ellipse`、`curve.ellipse.diameter`、`curve.ellipse.corner`、`curve.ellipse.from_foci`、`curve.ellipse.deformable`、`curve.ellipse.around_curve`
> 入口：主侧栏 Ellipse 按钮（左键 Ellipse，右下角三角打开 Ellipse 子工具栏）；Curve 菜单 Ellipse 下的 From Center、Diameter、From Foci；命令行 `Ellipse`

## 几种画法

```text
Ellipse（从中心）
  椭圆中心（选项：Vertical、Diameter、FromFoci、Corner、Deformable、MarkFoci=No）
  第一根轴的端点（定第一根轴的方向和半长）
  第二根轴的端点（只量到第一根轴的垂直距离）
  画好，命令结束

Diameter（直径）：第一根轴的起点 → 第一根轴的终点 → 第二根轴的端点
Corner（外框角点）：外框矩形的一个角 → 对角 → 椭圆正好内切在这个矩形里
FromFoci（两个焦点）：第一个焦点 → 第二个焦点 → 椭圆上的一点
```

| 情况 | 行为 |
|---|---|
| 所在平面 | 当前视图的构造平面；Vertical=Yes 时第二根轴沿构造平面的法线（竖起来的椭圆） |
| 两根轴一样长 | 照样生成（就是一个圆，但仍按椭圆的方式存） |
| 预览 | 每一步都跟着光标画出将要生成的椭圆，状态栏显示两根半轴的长度 |
| 结果 | 精确的椭圆（有理二次 NURBS），放在当前图层；Rhino 读出来也是椭圆 |
| Deformable=Yes | 改成普通的三次 NURBS 曲线（可以拉控制点自由变形），控制点数量用选项 PointCount 设定，默认 12 |
| MarkFoci=Yes | 在两个焦点各放一个点对象 |
| 捕捉 | Cen 吸到椭圆中心；Quad 吸到四个轴端点；End、Near、Mid 等照常 |
| 轴长为 0；两个焦点重合且椭圆上的点也在那里 | 拒绝，继续等 |
| Esc；撤销 | 取消；一步撤销 |
