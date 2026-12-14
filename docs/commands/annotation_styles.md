# 标注样式与出图杂项（Annotationstyles、EditAnnotationStyles、ScaleTextHeight、DrawOrder、HatchScale 等）

> 内部 ID：`drafting.annotationstyles`、`drafting.dup_annotation_style`、`drafting.edit_annotation_styles`、`drafting.import_annotation_styles`、`drafting.set_current_annotation_style`、`drafting.scale_text_height`、`drafting.arrowhead`、`drafting.dim_volume`、`drafting.find_text`、`drafting.draw_order`、`drafting.hatch_base`、`drafting.hatch_scale`、`drafting.togglehatchscaling`、`drafting.convert_dots`、`drafting.set_dimension_layer`、`edit.sel_annotation_style`、`edit.sel_font_use`
> 入口：Drafting 菜单；Drafting 工具栏；右侧面板栏新增 Annotation Styles 面板；命令行

## 流程

```text
Annotationstyles / EditAnnotationStyles   打开 Annotation Styles 面板：样式列表（当前的打勾）+ 选中样式的设置
                    设置分组：文字（字体、字高、颜色、对齐）、尺寸（小数位、单位、前后缀、比例）、
                    箭头（类型、大小）、尺寸线和延伸线（偏移、超出）、引线、公差
                    改了以后用这个样式的标注立即更新
DupAnnotationStyle  选一个样式 → 复制一份（名字加 “ 2”）
ImportAnnotationStyles  选 .3dm 文件 → 列出它的样式，勾选导入
SetCurrentAnnotationStyle  从列表选 → 之后新做的标注用它
ScaleTextHeight     选文字和标注，输入比例 → 字高按比例改（改的是物体自己的覆盖值）
Arrowhead           选标注或引线，选箭头类型（实心、空心、点、斜杠、无…）
DimVolume           选闭合物体，点位置 → 一个带体积数值的引线（数值跟着物体变）
FindText            输入要找的文字 → 选中包含它的文字和标注，视口缩放到它们；选项 Replace
DrawOrder           选物体 → BringToFront / SendToBack / BringForward / SendBackward 的合集（选项）
HatchBase           选填充，点新的基点 → 图案从这里开始
HatchScale          选填充，输入比例
Togglehatchscaling  开关：填充图案随视口缩放（打印比例）还是随模型
ConvertDots         选文字点 → 变成文字物体（或反过来，选项）
SetDimensionLayer   选一个图层 → 之后新做的标注都放在它上面（空：当前图层）
SelAnnotationStyle  从列表选样式 → 选中用它的标注
SelFontUse          从列表选字体 → 选中用它的文字和标注
```

| 情况 | 行为 |
|---|---|
| 样式 | 用 openNURBS 的 `ON_DimStyle`，存进文件，Rhino 打开一致 |
| 覆盖 | 单个标注改过的属性（覆盖）保留；面板里可以“恢复成样式的值” |
| 撤销 | 改样式一步（所有受影响的标注一起回去） |
