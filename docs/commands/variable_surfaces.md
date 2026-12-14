# 变距曲面工具（VariableFilletSrf、VariableChamferSrf、VariableBlendSrf、VariableOffsetSrf、FilletSrfToRail、FilletSrfCrv、ConnectSrf）

> 内部 ID：`surface.variable_fillet_srf`、`surface.variable_chamfer_srf`、`surface.variable_blend_srf`、`surface.variable_offset_srf`、`surface.fillet_srf_to_rail`、`surface.fillet_srf_crv`、`surface.connect_srf`
> 入口：Surface > Fillet/Blend/Offset；Surface Tools 工具栏；命令行

## 流程

```text
VariableFilletSrf   选两个曲面（点在要倒角的那一侧）→ 先按默认半径做出来，沿交线显示几个半径手柄
                    点手柄改数值或拖；选项 AddHandle（在交线上加一个）、RemoveHandle、RailType=DistFromEdge|RollingBall
                    回车完成 → 圆角曲面，两个曲面被修剪（选项 Trim=Yes）
VariableChamferSrf  同上，值是两边的距离
VariableBlendSrf    同上，每个手柄是混接的“鼓起”程度
VariableOffsetSrf   选曲面 → 四角各一个距离手柄（可加中间的），偏移出新曲面；选项 Tolerance
FilletSrfToRail     选曲面上的一条曲线（导轨）和另一个曲面 → 圆角的一边贴着导轨走（半径随之变化）
FilletSrfCrv        选曲面和一条曲线 → 在曲面和曲线之间做圆角面
ConnectSrf          选两个曲面（点在要延伸的边附近）→ 两个都延伸到相交并互相修剪，交线处圆角（选项 Radius，0 为尖角）
```

| 情况 | 行为 |
|---|---|
| 手柄 | 在视口里是点加数字，点数字可改；拖动时实时预览 |
| 过渡 | 手柄之间的值按三次插值平滑变化 |
| 公差 | 结果和两个曲面在文档公差内相切 |
| 失败 | 某段半径太大做不出来时那段标红，说明原因，不做 |
| 撤销 | 一步 |
