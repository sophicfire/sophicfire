# SubD 显示与基本体（SubDBox、SubDSphere 等，ToSubD、ToNURBS）

> 内部 ID：`subd.sub_dbox`、`subd.sub_dsphere`、`subd.sub_dcylinder`、`subd.sub_dcone`、`subd.sub_dtruncated_cone`、`subd.sub_dtorus`、`subd.sub_dplane`、`subd.sub_dellipsoid`、`subd.to_sub_d`、`subd.to_nurbs`、`view.sub_ddisplay_toggle`、`edit.sel_sub_d`
> 入口：SubD 菜单；SubD Tools 工具栏；命令行

## 流程

```text
SubDBox          两角 + 高（同 Box），选项 X/Y/Z 方向面数 <2>      → SubD 盒子（光滑的圆角形）
SubDSphere       中心 + 半径，选项 Type=QuadSphere|GlobeSphere
SubDCylinder     底圆 + 高，选项 环向面数 <8>、高度方向面数 <2>、Caps=Yes
SubDCone / SubDTruncatedCone / SubDTorus / SubDEllipsoid / SubDPlane   同上，参数照各自的 NURBS 命令（SubDPlane 另有 `Corners=Round`（默认，记住）：光滑显示时四角变圆；`Corners=Sharp`：正好铺满矩形）
ToSubD           选网格（或 NURBS 曲面），选项 Corners=Smooth|Sharp → SubD（网格的每个面成一个控制面）
ToNURBS          选 SubD → 多重曲面（每个四边面一块，拼起来 G1；尖角处尖）
SubDDisplayToggle  F7 似的切换：SubD 显示成光滑面 / 显示成方块控制网格；SubD 面板的显示级别是 0（全是方块）时，切换会把级别改回自动并显示成光滑
SelSubD          选所有 SubD
```

| 情况 | 行为 |
|---|---|
| 显示 | 光滑的极限面（细分几次得到的网格），加上控制网格线（像控制点那样可以开关） |
| 读写 | .3dm 里的 SubD 原样读写；Rhino 打开一致 |
| 控制点 | PointsOn 显示控制网格的点，可拖动，光滑面跟着变（拖动时实时） |
| 变换 | Move、Rotate、Scale、Mirror、Array 等对 SubD 都能用 |
| 其它命令 | 吃网格的命令（如 MeshBoolean、导出 STL）拿到 SubD 时用它的显示网格；吃 NURBS 的命令说明“先 ToNURBS” |
| 撤销 | 一步 |
