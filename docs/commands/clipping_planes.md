# 剖切面（ClippingPlane、EnableClippingPlane、DisableClippingPlane、SelClippingPlane）

> 内部 ID：`view.clipping_plane`、`display.enable_clipping_plane`、`display.disable_clipping_plane`、`edit.sel_clipping_plane`、`edit.sel_clipping_plane_in_viewport`
> 入口：View > Clipping Plane；Display / Set View 工具栏；命令行

## 流程

```text
ClippingPlane          选项 Viewports（默认：当前视口）；两角画一个矩形（在作业平面上）→ 剖切面物体
                       它的法线一侧被裁掉（矩形上画一个箭头表示朝哪边）
EnableClippingPlane    选剖切面 → 在当前视口（或选项指定的视口）生效
DisableClippingPlane   选剖切面 → 在当前视口不生效
SelClippingPlane       选所有剖切面
SelClippingPlaneInViewport  选在当前视口生效的剖切面
```

| 情况 | 行为 |
|---|---|
| 剖切面物体 | 一个矩形加法线箭头；可以 Move、Rotate、用 Gumball 拖，裁切实时跟着动 |
| 裁切范围 | 无限大的平面（矩形只是摆放它的手柄） |
| 被裁的东西 | 曲面、网格、曲线、点、标注都裁；剖切面自己不裁 |
| 多个 | 一个视口最多 8 个同时生效（显卡的限制），裁掉的是它们各自“后面”的并集 |
| 剖开处 | 先不填实心（看到的是面的内壁，背面颜色）；见第 4 节第 2 条 |
| 选择 | 被裁掉的部分点不到、框不到 |
| 文件 | 存成 Rhino 的剖切面物体（带“在哪些视口生效”），Rhino 打开一致 |
| 撤销 | 新建、移动一步；开关生效算视图设置，用 Undo View Change |
