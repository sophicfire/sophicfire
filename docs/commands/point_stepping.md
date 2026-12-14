# 控制点逐个走和隐藏（NextU/PrevU/NextV/PrevV、AddNext…、HidePt/ShowPt/InvertPt）

> 内部 ID：`edit.next_u`、`prev_u`、`next_v`、`prev_v`、`edit.add_next_u`、`add_prev_u`、`add_next_v`、`add_prev_v`、`edit.hide_pt`、`show_pt`、`invert_pt`
> 入口：Select Points 工具栏（NextU 左键、PrevU 右键……）；Edit > Control Points（Select Control Points > Next U 等、Hide Points）；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| NextU / PrevU | 每个选中的控制点换成它 U 方向的下一个 / 上一个（曲线就是沿曲线的下一个） |
| NextV / PrevV | 同上，V 方向（曲线上没有 V，说明） |
| AddNextU / AddPrevU / AddNextV / AddPrevV | 保留现在的选择，再把下一个 / 上一个也选上（连点几次就是选一排） |
| HidePt | 把选中的控制点藏起来（不画、不能选、不能捕捉） |
| ShowPt | 显示这个物体所有藏起来的控制点（选中它们，方便接着用） |
| InvertPt | 控制点打开的物体上：选中的变不选、不选的变选中（藏起来的不算） |

| 情况 | 行为 |
|---|---|
| 到头 | 开放方向走到尽头就停在最后一个（命令历史说“at the end”）；周期方向绕回第一个 |
| 网格顶点 | NextU 这些对网格不适用，说明；HidePt / ShowPt / InvertPt 网格顶点也可以 |
| 藏起来的点 | 跟着物体存在本次会话里，不进文件；物体被改（例如 Rebuild）后全部重新显示 |
| 撤销 | 都只是选择或显示的变化，不进模型撤销（和选物体一样） |
