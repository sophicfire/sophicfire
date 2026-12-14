# 轴测视图、单视口、1:1 缩放、截取视图（ViewCaptureToFile / ToClipboard）

> 内部 ID：`view.isometric`、`view.northeast_view`、`view.northwest_view`、`view.southeast_view`、`view.southwestview`、`view.one_view`、`view.close_viewport`、`view.zoom1_to1`、`view.view_capture_to_file`、`view.view_capture_to_clipboard`
> 入口：Set View、Isometric、View、Viewport Layout 工具栏；View 菜单；View > Capture > To File；View > Close Viewport；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| Isometric | 选项 NE / NW / SE / SW（默认 SW）：当前视口换成那个方向的平行轴测（方位 45°、俯角约 35.26°，三轴等长） |
| NortheastView 等四个 | 直接换成对应的轴测；标题写 “Northeast” 等 |
| OneView | 只留当前视口，铺满（不是最大化：其他视口关掉）；4View 回来 |
| CloseViewport | 关掉当前视口（只剩一个时不关，说明） |
| Zoom1To1 | 平行视口：屏幕上 1 毫米 = 模型 1 毫米（按屏幕的实际像素密度算；单位不是毫米时换算） |
| ViewCaptureToFile | 当前视口存成 PNG / JPG；选项 Width、Height（默认视口当前大小）、Scale（1–4 倍）、TransparentBackground、DrawGrid、DrawAxes；弹出存文件对话框 |
| ViewCaptureToClipboard | 同上，放到剪贴板（不弹对话框） |

| 情况 | 行为 |
|---|---|
| 轴测的方向 | 按世界坐标（不是构造平面）；视图历史记一步，UndoView 可回 |
| 截图大小和视口比例不同 | 保持视角中心，按新比例扩大视野（不裁、不拉伸） |
| 截图内容 | 只画视口（物体、选中高亮可选关、网格、坐标轴），不画标题和光标 |
| 截图的高分辨率 | 线宽、点大小按 Scale 放大，看起来和屏幕一样粗细 |
