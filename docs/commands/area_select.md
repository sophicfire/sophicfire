# 按区域和体积选择（SelBoundary、SelRectangular、SelCircular、SelFence、SelVolumeSphere）和 SelChain

> 内部 ID：`edit.sel_boundary`、`edit.sel_rectangular`、`edit.sel_circular`、`select.sel_fence`、`edit.sel_volume_sphere`、`edit.sel_chain`
> 入口：Edit > Select Objects > Area and Volume Select、Chain；Select 工具栏；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| SelBoundary | 选一条或几条闭合曲线：在当前视图里看，完全在曲线里面的物体都选上；选项 Crossing（碰到也算） |
| SelRectangular | 在视图里拖一个矩形（和框选一样，但不管从哪边拖）；选项 Window / Crossing |
| SelCircular | 在视图里点圆心、拖半径：圆里面的；选项 Window / Crossing |
| SelFence | 在视图里点一串点画折线，回车：和折线相交的物体都选上 |
| SelVolumeSphere | 点球心、给半径（3D）：在球里面的物体；选项 Window / Crossing |
| SelChain | 点一条曲线：和它首尾相接（端点在公差内）的曲线一串都选上；选项 ChainContinuity（Position / Tangency）在分叉处怎么走 |

| 情况 | 行为 |
|---|---|
| 判断里外 | SelBoundary、SelRectangular、SelCircular、SelFence 按屏幕上的样子（和框选一样）；SelVolumeSphere 按 3D 的位置 |
| 已选的 | 加进现有选择（Shift 一样）；按住 Cmd 时从选择里去掉 |
| 隐藏、锁定 | 不选 |
| 撤销 | 选择不进模型撤销 |
