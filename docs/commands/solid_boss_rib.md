# 凸台和加强筋（Boss、Rib、MirrorHole）

> 内部 ID：`solid.boss`、`solid.rib`、`solid.mirror_hole`
> 入口：Solid 菜单 > Solid Edit Tools；Solid Tools 工具栏；命令行

## 流程

```text
Boss         选平面闭合曲线 → 选实体 → 挤出方向（默认曲线平面的法线，朝向实体）
               选项 Mode=ToBoundary|Distance（长到碰到实体的面 / 给定高度）、Draft <0°>（拔模角）
Rib          选开放曲线 → 选实体 → 选项 Thickness <1>、Direction=Normal|Plane（筋往曲线所在平面的法线方向长 / 在平面里长）、
               Offset=Center|Side（曲线在筋的中间 / 一侧）
MirrorHole   选实体上的孔（选孔的内壁面）→ 给镜像平面（两点，或 作业平面 X / Y）→ 在另一侧打一个一样的孔
```

| 情况 | 行为 |
|---|---|
| 碰不到实体 | 提示 “The boss does not reach the solid.”，不改 |
| 结果 | 和原实体合成一个闭合的实体（不是开放面） |
| 预览 | 挤出 / 加厚的形状实时显示 |
| 撤销 | 一步 |
