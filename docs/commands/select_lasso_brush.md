# 套索、画笔和相连选择（Lasso、SelBrush、SelBrushPoints、SelBox、SelConnected）

> 内部 ID：`edit.lasso`、`edit.sel_brush`、`edit.sel_brush_points`、`edit.sel_box`、`edit.sel_connected`
> 入口：Edit 菜单 > Select Objects；Select 工具栏；命令行

## 流程

```text
Lasso            按住拖出一个任意形状的圈 → 圈里的物体选中（控制点开着时选点）；Shift 加选，Cmd 减选
SelBrush         按住拖：画笔扫过的物体选中；选项 BrushSize <20 像素>（光标旁显示圆圈）
SelBrushPoints   同上，只选控制点 / SubD 点
SelBox           像画 Box 一样给底面两角和高 → 盒子里（完全在内）的物体选中；选项 Crossing=Yes 碰到就选
SelConnected     选一个起点物体 → 选项 Type=Curves|Surfaces|Both、Tolerance <文件公差>
                   找出所有端点相接的曲线、共边的面，一层层往外扩，直到没有新的
```

| 情况 | 行为 |
|---|---|
| 被挡住的 | Lasso / SelBrush 和矩形框选一样：着色模式下只选看得到的（已有 `pickAllVisible`），线框下全选 |
| 子物体 | 部件模式（点 / 边 / 面）下 Lasso、SelBrush 选 SubD 部件 |
| 提示 | 命令行说选中了几个 |
| 撤销 | 选择不进撤销（和其他选择命令一样） |
