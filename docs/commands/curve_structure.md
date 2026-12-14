# MakeUniform、MakePeriodic、MakeNonPeriodic（曲线、曲面的节点结构）

> 内部 ID：`curve.make_uniform`、`edit.make_periodic`、`curve.make_non_periodic`
> 入口：Edit 菜单对应项；Curve Tools / Surface Tools 对应按钮（布局原有的位置）；命令行同名

## 流程

```text
MakeUniform / MakePeriodic / MakeNonPeriodic
  选曲线或曲面，回车（MakePeriodic 曲面：Direction=U|V|Both；Smooth=Yes）
  → 原地替换，命令行说明
```

| 情况 | 行为 |
|---|---|
| MakeUniform | 控制点不动、个数不变，节点改成等间距（夹紧的两端仍夹紧）；形状会稍变，命令行报最大偏差 |
| MakePeriodic（Smooth=Yes） | 闭合曲线变成周期曲线：接缝处光滑；控制点数不变或少几个（重复的去掉），形状在接缝附近变化，报最大偏差 |
| MakePeriodic（Smooth=No） | 形状不变：只把接缝处的节点结构改成周期形式（接缝处原来有折角就保留折角） |
| 不闭合的 | MakePeriodic：说明“只有闭合的才能变成周期的”，不变 |
| MakeNonPeriodic | 周期曲线变成夹紧曲线，形状完全不变（插节点），控制点数增加；本来就不是周期的说一声 |
| 曲面 | 按选的方向逐行做（MakePeriodic 需要那个方向闭合）；修剪过的面：改了曲面后修剪线保留（参数范围相同时），否则不做并说明 |
| 撤销 | 一步 |
