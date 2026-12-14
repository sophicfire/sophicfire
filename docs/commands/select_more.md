# 选择补全（SelID、SelLinetype、各种 SelDim、SelControlPoint、SelectionFilter 等）

> 内部 ID：`select.sel_id`、`select.sel_linetype`、`select.sel_layer_number`、`select.sel_non_manifold`、`edit.sel_extrusion`、`edit.sel_leader`、`edit.sel_dim_linear`、`edit.sel_dim_angular`、`edit.sel_dim_radial`、`edit.sel_dim_ordinate`、`edit.sel_dim_centermark`、`edit.sel_dim_override`、`edit.sel_dim_text_override`、`select.sel_control_point`、`select.sel_controls`、`edit.selection_filter`、`select.selection_filter_none`、`select.sel_picture`、`select.sel_volume_object`
> 入口：Edit > Select Objects；Select 工具栏；状态栏 Filter；命令行

## 流程

```text
SelID                  输入物体 ID（GUID，可粘贴）→ 选中它
SelLinetype            从列表选线型 → 选中用这个线型的物体（按图层的也算）
SelLayerNumber         输入图层序号 → 选中那个图层上的物体
SelNonManifold         选中非流形的网格和多重曲面（一条边连了 3 个以上的面）
SelExtrusion           选中挤出物体
SelLeader              选中引线
SelDimLinear / Angular / Radial / Ordinate / Centermark   选中对应种类的标注
SelDimOverride         选中改过样式（和所用样式不同）的标注
SelDimTextOverride     选中文字被手改过（不是量出来的数）的标注
SelControlPoint        选中所有显示中的控制点
SelControls            选中控制物体（笼子等，配合 Cage 那张卡；没有时什么都不选）
SelPicture             选中图片物体
SelVolumeObject        选中闭合的物体（闭合曲面、多重曲面、网格）
SelectionFilter        打开选择过滤器：一排勾选（点、曲线、曲面、多重曲面、网格、标注、灯光、图块、控制点、SubD、剖切面…）
                       不勾的种类点不到、框不到；状态栏 Filter 按钮点开它，过滤生效时按钮高亮
SelectionFilterNone    清掉过滤（全部可选）
```

| 情况 | 行为 |
|---|---|
| 隐藏、锁定的物体 | 都不选（和已有的 Sel 命令一样） |
| 报告 | 选中几个，没有就说“没有” |
| 过滤器和命令自己的过滤 | 两个都要满足（比如 Pull 只要曲线，过滤器又关了曲线，就什么都点不到，并提示过滤器开着） |
| 过滤器的设置 | 记住，下次打开 Sophicfire 还在 |
