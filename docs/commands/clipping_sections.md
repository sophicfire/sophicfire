# 剖面（ClippingSections、ExtractClippingSections、ExtractClippingSlices 等）

> 内部 ID：`drafting.clipping_sections`、`drafting.clear_clipping_sections`、`drafting.extract_clipping_sections`、`drafting.extract_clipping_slices`、`drafting.view_clipping_sections`、`drafting.save_clipping_section_views`、`drafting.save_clipping_section_cplanes`
> 入口：Drafting > Clipping Sections；Drafting 工具栏；命令行

## 流程

```text
（显示）                      剖切面上新增属性：剖面显示 Fill=Solid|Hatch|None、填充图案、颜色、剖面线宽
                             闭合物体被剖开处画实心（或图案），剖面线加粗；开放物体只画剖面线
ClippingSections              选剖切面 → 打开 / 关闭它的剖面显示（选项 Fill、Pattern、Color、LineWidth）
ClearClippingSections         选剖切面 → 关闭剖面显示
ExtractClippingSections       选剖切面 → 剖面线变成曲线（闭合的成为闭合曲线），选项 Hatch=Yes 同时生成填充物体
ExtractClippingSlices         选剖切面，给间距和份数 → 沿法线方向等距地切出多组剖面线（等高线似的）
ViewClippingSections          选剖切面 → 当前视口转到正对剖切面（看剖面）
SaveClippingSectionViews      选剖切面 → 每个存成一个命名视图（名字 = 剖切面名）
SaveClippingSectionCPlanes    选剖切面 → 每个存成一个命名作业平面
```

| 情况 | 行为 |
|---|---|
| 实心封口 | 按剖切面和闭合物体求截面（闭合曲线），在剖切面上画成实心面；跟着剖切面拖动实时更新 |
| 颜色 | 默认用物体的显示颜色，可在剖切面上统一改 |
| 速度 | 转视角不重算（截面只在物体或剖切面变化时算） |
| 文件 | 剖面属性存在剖切面上（Rhino 8 的剖面属性），Rhino 打开一致 |
| 撤销 | 改属性一步；提取一步 |
