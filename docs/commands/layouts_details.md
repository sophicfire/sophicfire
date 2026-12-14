# 图纸布局和详图（Layout、NewLayout、Detail、ChangeSpace、详图里的显示 / 隐藏）

> 内部 ID：`view.layout`、`view.new_layout`、`window.layouts`、`view.detail`、`drafting.change_space`、`drafting.layout_properties`、`view.import_layout`、`edit.hide_in_detail`、`edit.show_in_detail`、`edit.hide_layers_in_detail`、`edit.show_layers_in_detail`、`edit.show_selected_in_detail`
> 命令：`Layout`、`NewLayout`、`Layouts`、`Detail`、`ChangeSpace`、`LayoutProperties`、`ImportLayout`、`HideInDetail`、`ShowInDetail`、`HideLayersInDetail`、`ShowLayersInDetail`、`ShowSelectedInDetail`
> 入口：View 菜单 → Page Layout；视图区下方的标签（Perspective、Top……之后多一个个图纸页）；右侧 Layouts 面板；命令行

## 流程

```text
NewLayout        名字、纸张大小（A0–A4、Letter……、自定义）、方向、先放几个详图（0–4，排好）→ 新的一页，切过去
Layout           切到某一页（或回模型视图）
Layouts（面板）  列出所有页：新建、复制、改名、删除、排序、改纸张
Detail           在页上拉矩形 → 一个详图（窗口），选项：视图（Top、Front、Perspective……）、比例（1:100 等）、显示模式
ChangeSpace      选物体 → 在页面空间和模型空间之间移动（页上的物体只出现在这页）
详图里双击        进到详图里：可以平移、缩放、编辑模型；双击外面回到页面；Lock 锁住比例和视角
LayoutProperties 纸张、单位、页边距
ImportLayout     从别的 3dm 导入一页（带详图和页上的物体）
HideInDetail / ShowInDetail / ShowSelectedInDetail   在当前详图里隐藏 / 显示选中的物体（只影响这个详图）
HideLayersInDetail / ShowLayersInDetail   同上，按图层
```

| 情况 | 行为 |
|---|---|
| 保存 / 打开 | 页、详图、页上的物体都在 3dm 里，Rhino 打开也是同样的页 |
| 页面视图里画东西 | 默认画在页面空间（只在这页） |
| 撤销 | 新建页、详图、改属性各一步 |
