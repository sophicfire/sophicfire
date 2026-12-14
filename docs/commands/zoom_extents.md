# ZoomExtents、ZoomSelected（缩放到全部 / 到所选）

> 内部 ID：`view.zoom_extents`、`view.zoom.all_extents`、`view.zoom_selected`、`view.zoom_all_selected`
> 入口：Standard 标签的 ZE、ZS 按钮；Set View 标签；View 子工具栏；View > Zoom 菜单；命令行 `ZoomExtents`、`ZoomSelected`

## 行为

| 命令 | 做什么 |
|---|---|
| ZoomExtents | 当前视图缩放到所有可见物体都在画面里 |
| 右键：All | 四个视图都这样做 |
| ZoomSelected | 当前视图缩放到选中的物体；没选就先让你选，回车后缩放 |
| 右键：All | 四个视图都缩放到选中的物体 |

| 情况 | 行为 |
|---|---|
| 正交视图（Top、Front、Right） | 画面中心移到物体范围的中心，缩放到刚好装下，四周留一点边 |
| Perspective | 视线方向和镜头不变，相机沿视线前后移动并平移，直到物体刚好装下 |
| 只看可见的 | 隐藏图层上的物体不算；锁定图层上的算（看得见） |
| 文件是空的 | 回到默认视图（看着原点附近的网格） |
| 只有很小的物体（如一条极短的线） | 至少显示一个合理的范围，不会放大到无限大 |
| 撤销 | 视图变化不进模型的撤销（和现在平移、旋转视图一样） |
