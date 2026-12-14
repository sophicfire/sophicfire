# 按用户数据选择、控制点区域选择、其他选择（SelKey、SelKeyValue、SelValue、SelControlPointRegion、Deselectconnectedpoints、SelLight、SelVolumePipe）

> 内部 ID：`select.sel_key`、`select.sel_key_value`、`select.sel_value`、`select.sel_control_point_region`、`select.deselectconnectedpoints`、`edit.sel_light`、`edit.sel_volume_pipe`
> 入口：Select 菜单；Select 标签；命令行

## 流程

```text
SelKeyValue             输入键，再输入值（可用 *）→ 选中这个键等于这个值的物体
SelValue                输入值（可用 *）→ 选中任何键等于这个值的物体
SelControlPointRegion   选曲面（控制点已显示）→ 点一个控制点、再点一个：选中 U、V 范围在这两点之间的一块控制点
Deselectconnectedpoints 已选的控制点中，去掉和点击的那个控制点连成一片（相邻）的那些
SelLight                选中所有灯光（Sophicfire 没有灯光物体时提示“没有灯光”）
SelVolumePipe           选一条曲线、半径 → 选中整个落在这根管子（曲线外 Radius 以内）里的物体
```

| 情况 | 行为 |
|---|---|
| 没有匹配的 | 说“没有物体”，选择不变 |
| 锁定或隐藏的物体 | 不选 |
| 撤销 | 选择不算撤销步骤（和别的 Sel 命令一样） |
