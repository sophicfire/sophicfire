# SelLine、SelPolyline、SelSmall、SelVisible、SelSelfIntersectingCrv（按类型、大小、可见、自交选取）

> 内部 ID：`edit.sel_line`、`edit.sel_polyline`、`edit.sel_small`、`edit.sel_visible`、`edit.sel_self_intersecting_crv`
> 入口：Edit > Select Objects 子菜单；Select 工具栏对应按钮（布局原有的位置）；命令行同名

## 流程

```text
SelLine / SelPolyline / SelSelfIntersectingCrv / SelVisible
  → 直接选中（加到已有选择里），命令行 “3 lines added to the selection.”
SelSmall
  尺寸 <0.1>：（包围盒对角线小于它的物体）
```

| 情况 | 行为 |
|---|---|
| SelLine | 直线：线段物体，以及只有一段直线的多段线/NURBS 曲线（两个控制点的 1 次曲线） |
| SelPolyline | 多段线：多段直线连成的（多段线物体、全是直线段的多重曲线、1 次 NURBS 有 3 个以上控制点） |
| SelVisible | 当前视图里画得出来的物体（可见、不在隐藏图层、在视图范围内至少部分可见） |
| SelSelfIntersectingCrv | 自交的曲线（包括闭合曲线中间交叉，不含首尾相接） |
| 规则 | 和其它选取命令一样：隐藏、锁定的不选；加到已有选择里 |
