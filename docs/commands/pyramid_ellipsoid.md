# Pyramid、TruncatedPyramid、Ellipsoid（基本实体再补一批）

> 内部 ID：`solid.pyramid`、`solid.truncated_pyramid`、`solid.ellipsoid`、`solid.ellipsoid.diameter`、`.corner`、`.from_foci`
> 入口：左侧栏 Solid 弹出工具栏；Solid 菜单；命令行

## 流程

```text
Pyramid
  底面中心（选项：NumSides、Circumscribed、Edge、Vertical）
  角点或半径
  高度
    → 封闭实体：N 个三角形侧面 + 1 个底面

TruncatedPyramid
  底面（同上）
  高度（选项：BothSides=No）
  顶面半径（选项：Diameter；点一下时按到轴的距离算）
    → 封闭实体：N 个四边形侧面 + 上下两个面

Ellipsoid
  中心（选项：Diameter、Corner、FromFoci、Vertical）
  第一根轴的端点
  第二根轴的端点（只量到第一根轴的垂直距离）
  第三根轴的端点（只量到前两根轴所在平面的垂直距离；也可以输入数字）
    → 封闭实体：一张两端收成极点的曲面
```

| 情况 | 行为 |
|---|---|
| 高度方向（Pyramid、TruncatedPyramid） | 垂直于底面，光标或负数在下方就往下；顶点在底面中心正上方 |
| Edge | 按一条边定底面，和 Polygon 相同；中心由多边形算出 |
| TruncatedPyramid 顶面 | 边数和方向跟底面相同，半径量到角点 |
| 顶面半径等于底面半径 | 允许，就是棱柱 |
| 顶面半径为 0 | 拒绝，提示用 Pyramid |
| Ellipsoid：Diameter | 第一根轴的两端 → 第二根轴端点 → 第三根轴端点 |
| Ellipsoid：Corner | 外框矩形的两个对角 → 第三根轴端点 |
| Ellipsoid：FromFoci | 两个焦点 → 椭球上一点；绕焦点连线转一圈（第二、第三根轴相等） |
| 三根轴相等 | 照样生成，形状就是球，结构和椭球一样 |
| 半径、高度、轴长为 0 | 拒绝，继续等 |
| 放置 | 当前图层；生成后被选中 |
| Esc；撤销 | 取消，不生成对象；一步撤销 |
