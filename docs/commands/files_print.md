# 文件操作和打印（Duplicate、Rename、MoveTo、SaveAsTemplate、ExportWithOrigin、Print、PrintDisplay）

> 内部 ID：`file.duplicate`、`file.rename`、`file.move_to`、`file.save_as_template`、`file.export_with_origin`、`file.print`、`view.print_display`
> 命令：`Duplicate`、`Rename`、`MoveTo`、`SaveAsTemplate`、`ExportWithOrigin`、`Print`、`PrintDisplay`
> 入口：File 菜单；命令行；`Cmd + P` 打印

## 流程

```text
Duplicate        当前文件复制一份，开在新窗口（未命名，“xxx 副本”），原文件不动
Rename           给当前文件改名（磁盘上的文件跟着改；没存过的先问存在哪）
MoveTo           把当前文件移到别的文件夹（Finder 那样移动，之后在新位置继续编辑）
SaveAsTemplate   当前文件存成模板（放进模板文件夹），以后 New Using Template 能选
ExportWithOrigin 选物体 → 点一个基点 → 导出（3dm / OBJ / STL / DXF 等已有的导出格式），基点放到导出文件的原点
Print（Cmd+P）   打印窗口：
                    打印什么   当前视口 / 某个图纸页 / 所有图纸页
                    纸张       大小、方向；图纸页用它自己的纸张
                    比例       视口：按窗口 / 1:n；图纸页：1:1
                    颜色       彩色 / 黑白 / 按打印颜色
                    线宽       按物体的打印线宽；最细的线 0.1 mm
                    范围       视口：窗口、范围（框选）、全部物体
                  → 打印机或 “存成 PDF”（矢量 PDF，线是线）
PrintDisplay     视口里按打印时的线宽、颜色显示（On / Off；线宽可以按比例放大，方便看）
```

| 情况 | 行为 |
|---|---|
| 打印的线 | 用打印线宽和打印颜色（物体、图层上的设置）；没设的用显示颜色和默认 0.18 mm |
| 着色视口 | 着色部分打成图片（分辨率可选，默认 300 dpi），线和文字仍是矢量 |
| 图纸页 | 详图里的模型按详图的比例和显示模式，页面上的线、文字、图框按页面 |
| 没存过的文件 Rename / MoveTo | 先走“存储为” |
| Duplicate 的撤销 | 新窗口的撤销是空的 |
