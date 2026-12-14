# Sketch 建筑工具之五——楼梯（单跑、双跑、旋转楼梯、自动扶梯）

> 内部 ID：`SketchStair`、`SketchStairU`、`SketchSpiralStair`、`SketchEscalator`
> 入口：顶部 Sketch 菜单 → Stairs 子菜单；Sketch 工具栏的 Stairs 按钮（弹出一排）；命令行

## 流程

```text
SketchStair        点起点（第一级踢面的底边一端）→ 点方向（上楼的方向）→ 选项 → 回车：一跑楼梯，宽度在方向的右边
                   Style=Solid（实心踏步一直到地）| Slab（踏步下面一块斜板，板厚 Slab）| Stringers（两边各一根斜梁，踏步是板）| Mono（中间一根斜梁，踏步是板）
                   Width（a）、Riser（b，踢面高）、Tread（c，踏面深）、Risers（级数）、Slab（d，板厚 / 踏板厚）、StringerWidth（e）、StringerDepth（f）
                   RailOffset（g）、RailHeight（h）：两边各一条扶手引导线（单独的线），离边 g、在踏步前缘上方 h
SketchStairU       同上，两跑折回（中间平台）：Width、Riser、Tread、Gap（两跑之间的空隙）、Risers1、Risers2、Hand=Right | Left（第二跑在哪一边）、
                   Style=Solid | Slab | Stringers；Stringers 时 StringerType=Rect | Channel（槽钢截面）、StringerWidth、StringerDepth
SketchSpiralStair  点中心 → 点第一级的方向 → Width（踏步长，从中柱边量）、Riser、Angle（每级转的角度）、Risers、Thickness（踏板厚）、
                   Pole（中柱直径）、RailOffset、RailHeight、Rails=Yes（扶手引导线 + 每级一根竖杆）、Turn=Left | Right
SketchEscalator    点下端（梯级的下端中点）→ 点上端（定高度和方向；或 Height=… 只点方向）→ Width（梯级宽，默认 1000 mm）、Side（两边侧板厚）→ 回车
                   30° 倾斜，上下各有一段平的梯级；两边侧板（扶手带高 900 mm）
```

| 情况 | 行为 |
|---|---|
| 结果 | 一部楼梯一个 Sketch 物体，成群组（不和地面、墙粘住）；扶手引导线是这个物体里的单独的线（跟着楼梯移动、复制） |
| 预览 | 回车前一直显示线框，改选项马上重画；命令行显示总高、总长、坡度角 |
| 撤销 | 一步 |
