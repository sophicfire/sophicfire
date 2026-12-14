# 更多显示模式（Ghosted、X-Ray、Arctic、Monochrome、Pen）

> 内部 ID：`view.ghosted`、`display.ghostedviewportdisplaymode`、`view.xray`、`display.x_rayviewportdisplaymode`、`view.arctic`、`display.arcticdisplaymode`、`view.monochrome`、`display.monochromeviewportdisplaymode`、`view.pen`、`display.pendisplaymode`、`display.setallviewportsto_…`
> 入口：View 菜单；Display 工具栏（左键：当前视口；右键：所有视口）；视口标题的下拉菜单；命令行

## 各个模式

| 模式 | 面 | 线 | 遮挡 |
|---|---|---|---|
| Ghosted | 着色，半透明（约 50%） | 照常，后面的线也看得见（淡一些） | 面不挡线；面之间按远近叠 |
| X-Ray | 着色，不透明 | 所有线都在最前面，后面的也画（被挡住的部分淡一些） | 面挡面，不挡线 |
| Arctic | 白色，柔和的四周光（没有方向性的明暗，凹处稍暗） | 只画外轮廓和锐边，浅灰 | 照常 |
| Monochrome | 统一的浅灰（不用图层颜色），同 Shaded 的光照 | 黑色细线 | 照常 |
| Pen | 白色、不着色（纯白） | 黑色，外轮廓和锐边加粗 | 照常（面挡住后面的线） |

| 情况 | 行为 |
|---|---|
| 左键 / 右键 | 左键只改当前视口；右键所有视口 |
| 视口标题菜单 | 列出全部模式，当前的打勾 |
| 背景 | Arctic、Pen：白色背景；其他照常 |
| 网格 | 照常（Pen、Arctic 浅一些） |
| 截图 | ViewCaptureToFile 按视口当前的模式画 |
| 存文件 | 每个视口的模式不存进文件（和现在的 Wireframe / Shaded 一样） |
