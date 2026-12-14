# InsertControlPoint、RemoveControlPoint、InsertEditPoint、InsertKink（加删控制点、加编辑点、加折点）

> 内部 ID：`edit.insert_control_point`、`edit.remove_control_point`、`edit.insert_edit_point`、`edit.insert_kink`
> 入口：Edit > Control Points 子菜单；Point Editing 工具栏对应按钮（布局原有的位置）；命令行同名

## 流程

```text
InsertControlPoint
  选曲线（或曲面：Direction=U/V/Both）
  在控制多边形上点位置（可连续点，回车结束）
RemoveControlPoint
  选曲线；点要删的控制点（可连续），回车
InsertEditPoint
  选曲线；在曲线上点位置（可连续），回车
InsertKink
  选曲线；在曲线上点位置（可连续），回车 → 那里节点重数 = 次数，曲线形状不变，但控制点可以拉出尖角
```

| 情况 | 行为 |
|---|---|
| InsertControlPoint | 在点击处所在的控制多边形段上插入，曲线形状变化尽量小（用插节点再按需要调整），控制点数 +1 |
| RemoveControlPoint | 删掉该点，控制点数 -1；两端点不能删（说明原因）；剩下的点数不能少于次数 + 1 |
| InsertEditPoint | 曲线经过点击处，形状不变（插节点），并显示控制点 |
| InsertKink | 在点击处插满重数的节点；曲线形状不变 |
| 曲面（InsertControlPoint） | 沿 U、V 或两个方向在点击处插一整排 |
| 撤销 | 整个命令一步 |
