# Line 的选项（一）Angled、Bisector、FourPoint、Normal

> 内部 ID：`curve.line`、`curve.line.angled`、`.bisector`、`.from_4_points`、`.four_point`、`.normal_to_surface`、`.normal`
> 入口：Curve > Line 子菜单；左边工具栏 Polyline 弹出栏里的 Lines 子工具栏（布局原有的位置，WhereIs 可以看到）；Line 命令起点提示里的选项

## 流程

### Angled（按和一条参考方向的夹角画）

```text
Line Angled（或 Line 起点提示里点 Angled）
  参考线起点 → 参考线终点（定一个方向，例如沿着一条已有的边捕捉两点）
  角度（输入，例如 30；正的逆时针，在构造平面里看）
  起点
  终点（只用鼠标定长度：线已经被锁在那个角度上；也可以输入长度）
  → 一条和参考方向成 30° 的线
```

### Bisector（角平分线）

```text
Line Bisector
  角的顶点
  角的一边上的一点
  角的另一边上的一点
  终点（只定长度：线已经在两边正中间的方向上）
  → 从顶点出发、平分这个角的一条线
```

### FourPoint（前两点定方向，后两点定线）

```text
Line FourPoint
  方向的起点 → 方向的终点
  线的起点（可以在任何地方）
  线的终点（锁在那个方向上，只定长度）
  → 和前两点那条连线平行的一条线
```

### Normal（从曲面上沿法线拉出）

```text
Line Normal
  曲面（或多重曲面的面）上的一点（光标下的面，和 OrientOnSrf 一样）
  终点（锁在那一点的法线上，只定长度；输入负数朝反方向）
  选项：Flip（法线反过来）
  → 垂直于曲面的一条线
```

| 情况 | 行为 |
|---|---|
| BothSides | 四个都可以带 BothSides：起点当中点，往两边对称画（菜单里有 “Angled, BothSides” 等） |
| 锁定方向后 | 和现在输入长度后一样：光标只决定长度和正反，预览线一直在锁定的方向上 |
| Angled 的角度在哪个平面里转 | 当前构造平面；参考方向不在构造平面里时，在“参考方向和构造平面法线”张成的那个平面里转 |
| Bisector 的两边重合（0° 或 180°） | 0°：说角是 0；180°：平分线是垂直于两边的方向（在构造平面里） |
| Normal 点在修剪掉的地方 | 不接受，和 OrientOnSrf 一样只在面上取点 |
| 撤销 | 和 Line 一样，一条线一步 |
