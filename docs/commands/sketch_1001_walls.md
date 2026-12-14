# Sketch 建筑工具之四——墙（由线成墙、开洞口、墙面凹槽）

> 内部 ID：`SketchWall`、`SketchOpening`、`SketchGroove`
> 入口：顶部 Sketch 菜单 → Walls 子菜单；Sketch 工具栏的 Walls 按钮（弹出一排）；命令行

## 流程

```text
SketchWall     点一条线（一串单独的线 = 整串；面的边 = 那个面的外圈）→ Align=Left | Center | Right（墙在线的哪一边，顺着线走的方向看）、
               Thickness（默认 200 mm）、Height（默认 3000 mm）、Group=Yes（成群组）→ 回车
               闭合的一圈 → 一圈墙（转角斜接）；不闭合 → 两头是平的墙头
SketchOpening  点墙面上的一点（洞口的下边中点）→ Width（默认 900）、Height（默认 2100）→ 回车：在面上画矩形，往里推穿整个墙厚（墙后面没有平行的面就只推进 Depth）
SketchGroove   点一个立面上的一点（第一道槽的下边）→ Outer（槽口宽 a）、Inner（槽底宽 b，等于 a 是方槽，小于 a 是梯形槽）、Depth（深 c）、
               Spacing（相邻两道槽的中心距 d）、Count（几道）→ 回车：横穿整个面的水平槽
```

| 情况 | 行为 |
|---|---|
| 墙的线不在一个水平面上 | 拒绝，提示“墙线要在一个水平面上” |
| 洞口超出墙面 | 拒绝 |
| 撤销 | 每个命令一步 |
