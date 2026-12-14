# SubD 建模的模式和快捷键（物体 / 点 / 边 / 面，G/R/S，E、C、L、P、J 等）

> 内部 ID：`subd.mode_object`、`subd.mode_vertex`、`subd.mode_edge`、`subd.mode_face`

## 流程

```text
快捷键（命令行为空、没有命令在运行、焦点不在文字框里时生效；命令行里打字照常）
  0 / 1 / 2 / 3     物体 / 点 / 边 / 面模式（和 SelectionFilterVertices 等同一套；状态栏显示当前模式）
  G / R / S         Gumball 显示移动 / 旋转 / 缩放的手柄（不是 Blender 那种按下就进入拖动）
  E / Shift+E       挤出面 / 挤出边（subd_extrude_cap.md）
  C                 切割（subd_cut_loopcut.md）
  L                 环切
  P                 封口
  J / Shift+J       松弛选中部分 / 整个物体（subd_stitch_relax.md）
  B                 框选模式开关：开着时直接拖就是框选（不用按住 Shift）
  O / Shift+O       选中物体移到原点（包围盒中心）/ 同时切到世界坐标
  F                 缩放到选中的（没选就全部）
  X / Delete        删除选中的部件或物体
  Tab               方块 / 光滑显示切换（已做）
Gumball 的方向     选一个面：Z 沿面的法线、X 沿它的第一条边；选一条边：X 沿边、Z 沿两侧面法线的平均；
                    其它：物体自己的方向；拖动过程中方向不变
旋转吸附           Gumball 旋转：自由 / 按角度吸附（默认 15°）/ 90°；状态栏一个按钮切换
```

| 情况 | 行为 |
|---|---|
| 和已有快捷键冲突 | 这些单键只在“命令行为空、没有命令运行”时生效；已有的 Cmd 组合键不变 |
| 物体模式 | 和现在一样选物体 |
| 模式切换 | 清掉当前选择 |
