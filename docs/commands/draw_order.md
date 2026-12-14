# BringToFront、SendToBack、BringForward、SendBackward、ClearDrawOrder（绘制顺序）

> 内部 ID：`edit.bring_to_front`、`edit.send_to_back`、`edit.bring_forward`、`edit.send_backward`、`edit.clear_draw_order`
> 入口：Edit 菜单 / Drafting 对应项；Drafting 标签的绘制顺序按钮（布局原有的位置）；命令行同名

## 流程

```text
BringToFront / SendToBack / BringForward / SendBackward / ClearDrawOrder
  选物体，回车（先选好的直接做） → 命令行 “2 objects brought to the front.”
```

| 情况 | 行为 |
|---|---|
| 顺序存在哪 | 每个物体一个绘制顺序号（随文件保存，openNURBS 自带这个属性，Rhino 打开也认）；0 表示“没设”（按添加的先后） |
| BringToFront | 设为比所有物体都大的号 |
| SendToBack | 设为比所有物体都小的号（负数） |
| BringForward / SendBackward | 和它重叠的物体（屏幕上包围盒相交）里，跳到下一个比它高/低的号之上/之下 |
| ClearDrawOrder | 号清零 |
| 画法 | 不用深度遮挡的东西（线框视图里的所有线、平面视图里的曲线、填充、标注、点）按号从小到大画；号相同按添加先后 |
| 撤销 | 一步 |
