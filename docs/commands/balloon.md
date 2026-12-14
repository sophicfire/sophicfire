# 气球造型（BalloonTube：画线成圆头管；断开、连接、补间；Inflate：真的充气）

> 内部 ID：`subd.balloon_tube`、`subd.balloon_break`、`subd.balloon_join`、`subd.inflate`
> 命令：`BalloonTube`、`BalloonBreak`、`BalloonJoin`、`Inflate`
> 入口：SubD 菜单 → Balloon；新的 “Balloon” 工具栏标签（和 Sculpt 放一起）；命令行

## 流程

```text
BalloonTube    点点 → 一根气球管：
                 Radius=0.18（文件单位，按模型大小换算）、Curve=CatmullRom|Centripetal|Chordal、
                 Plane=CPlane|XY|XZ|YZ（加 Offset）、SnapToBalloons=Yes（点在已有气球上时贴着它的表面，
                 SnapOffset=0：一半埋进去）、Closed=No（闭合成环）、Caps=Round；Enter 完成、Esc 取消
               → 一个 SubD 管（截面 8 段，沿线按长度分段，两头圆头；Output=SubD|NURBS）
               中线曲线一起留着（History：改中线，管子跟着变；Rebuild 改控制点数 2–128，默认 6）
BalloonBreak   点在一根气球管上 → 在那里断开，去掉一个半径长的一截，两边各加圆头（闭合的环变成一根开放的管）
BalloonJoin    选两根开放的管（半径相差不超过 2%）→ 最近的两头连起来：Bridge=Straight|Tangent
               （Tangent：顺着两头的方向连一段三次曲线）；只选一根：首尾连成环
补间、阵列、镜像   用已有命令：TweenCurves（中线）、ArrayLinear / ArrayPolar、Mirror（History 跟着走）
Inflate        选一条闭合的平面曲线（或一张平面的、修剪过的面）→ 两片布缝在一起充气：
                 Pressure=1、Stretch=0.1（布的伸长）、Iterations=Live|数值、Thickness=0（0：一张封闭的面）
               → 鼓起的 SubD（边缘是缝线，SubD 折边），像充气枕头、气球字
```

| 情况 | 行为 |
|---|---|
| Inflate 的做法 | 平面网格按曲线三角化，上下两片缝边，按体积给压力，弹簧保持布长，一直算到稳定（Live）或算够步数 |
| 撤销 | 每个命令一步；画管时 Undo 去掉最后一个点 |
