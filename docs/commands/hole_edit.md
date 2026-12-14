# 已有的孔再编辑（MoveHole、CopyHole、RotateHole、ArrayHole、ArrayHolePolar）

> 内部 ID：`solid.move_hole`、`solid.copy_hole`、`solid.rotate_hole`、`solid.array_hole`、`solid.array_hole_polar`
> 入口：左边 BooleanUnion 按钮的 Solid Tools 子工具栏、Solid Tools 标签的这一排开孔按钮；Solid 菜单；命令行

## 各个命令

```text
MoveHole（右键 CopyHole）
  点孔的边（可以点同一个实体上的几个孔，回车）
  移动的起点 → 终点（可以锁点、正交、输入距离）
    命令行选项：Copy=No（右键按钮直接是 Yes：原来的孔保留）
  → 孔挪到新位置，原来的位置补平

RotateHole
  点孔的边（可以几个，回车）
  旋转中心（在孔所在的面上） → 角度（输入数字或点两点）
    选项：Copy=No
  → 孔绕面的法线转过去（方孔会跟着转方向，圆孔只是换位置）

ArrayHole
  点一个孔的边
  X 方向的个数、Y 方向的个数（默认 3 × 1）
  X 方向的间距、Y 方向的间距（点两点或输入数字；方向沿构造平面的 X、Y，投影到孔所在的面上）
  → 原来的孔保留，按网格在同一个面上多打这么多个

ArrayHolePolar
  点一个孔的边
  阵列中心 → 个数（默认 6，包括原来那个）→ 总角度（默认 360°）
  → 绕中心、沿面的法线方向转着打一圈
```

| 情况 | 行为 |
|---|---|
| 能编辑的孔 | 直的孔：孔壁沿同一个方向，入口是平面上的一条封闭轮廓（RoundHole、MakeHole 打的，或者布尔运算挖出来的直孔）；通孔和盲孔都行 |
| 新位置的孔 | 和原来的一样：同样的轮廓、方向；盲孔同样的深度；通孔仍然打通 |
| 新位置超出了面、和别的孔重叠、打到边上 | 照样按布尔运算打（可能变成缺口）；完全打不到实体就提示，不改 |
| 撤销 | 一步撤销 |
| 预览 | 拖动终点 / 角度时，显示孔在新位置的轮廓 |
