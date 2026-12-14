# 视图操作（UndoView/RedoView、Zoom 各种、SetView、Plan、4View、MaxViewport、RotateView、Pan）

> 内部 ID：`view.undo_view`、`view.redo_view`、`view.zoom`、`view.zoom_dynamic`、`view.zoom_target`、`view.zoombyscalefactor`、`view.set_view`、`view.plan`、`view.4_view`、`view.4_viewthen_zoom_all_extents`、`view.max_viewport`、`view.rotate_view`、`view.rotate_camera`、`view.pan`
> 入口：Standard 标签的这几个按钮和 Set View 子工具栏；View 菜单；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| UndoView / RedoView | 当前视口退回上一个视角 / 再前进（平移、缩放、旋转、Zoom、SetView 都会记；每个视口各记各的，最多 50 步） |
| Zoom（Window） | 拖一个框，缩放到这个框 |
| Zoom Dynamic | 按住拖动，上推放大、下拉缩小 |
| Zoom Target | 拖一个框：框的中心成为新的视图中心（透视视口里也是旋转中心），再缩放到框 |
| Zoom Factor / Zoombyscalefactor | 输入倍数：大于 1 放大，小于 1 缩小（以视图中心为准） |
| SetView | 选项 World Top / Bottom / Front / Back / Right / Left / Perspective：当前视口换成那个视角（标题跟着改）；CPlane Top 等：正对当前构造平面的那一面 |
| Plan | 当前视口正对它的构造平面（透视视口变成从构造平面上方往下看） |
| 4View | 回到四个视口的标准布局（Top、Perspective、Front、Right），视角复位 |
| 4View then Zoom All Extents | 同上，再四个视口都 ZoomExtents |
| MaxViewport | 最大化 / 还原当前视口（和双击标题一样） |
| RotateView | 按住拖动旋转视图（平行视口也能转，转了以后标题加“*”表示不再是标准视角） |
| RotateCamera 上下左右（右键四个方向） | 每按一次转 15°（按住 Shift 时 5°） |
| Pan | 按住拖动平移 |

| 情况 | 行为 |
|---|---|
| 鼠标拖动的命令（Dynamic、RotateView、Pan） | 在视口里按下拖动做；松开就结束命令（Esc 也结束） |
| 记入视图历史 | 每个命令结束时记一步；鼠标中键、滚轮的操作也记（停下 0.5 秒后算一步） |
| 不改模型 | 都不进模型撤销 |
