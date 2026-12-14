# 文件设置和程序设置（DocumentProperties、网格精度、图纸线型、Options、导出 / 导入设置、提示设置）

> 内部 ID：`file.document_properties`、`drafting.document_properties_page_linetypes`、`display.meshdocumentproperties`、`tools.options`、`tools.options_export`、`tools.options_import`、`view.alertersettings`
> 命令：`DocumentProperties`、`DocumentPropertiesPageLinetypes`、`MeshDocumentProperties`、`Options`、`OptionsExport`、`OptionsImport`、`AlerterSettings`
> 入口：File → Settings...（文件的设置）；Sophicfire → Settings...（程序的设置，`Cmd + ,`）；Tools 菜单；命令行

## 流程

```text
DocumentProperties（File → Settings...）  这个文件的设置，一个窗口、左边分页：
    单位          模型单位、绝对公差、角度公差、距离显示（小数 / 分数）、小数位数
    显示精度      曲面转显示网格的精度：粗糙 / 平滑 / 自定义（最大角度、最大边长、最小边长……）—— MeshDocumentProperties 直接打开这一页
    注释          注释比例、模型空间按比例缩放
    线型          文件里的线型；图纸页的线型比例（DocumentPropertiesPageLinetypes 直接打开这一页）
    备注          文件备注（一段文字，存进 3dm）
    位置          地理位置（经纬度、北方向；Shadows 的太阳用它）
Options（Sophicfire → Settings...）           程序的设置，加几页：
    General       语言（已有）、启动时打开的文件、最近文件个数
    Files         自动保存（每几分钟、存在哪）、默认的打开 / 保存文件夹、模板文件夹
    View          透视视图转动方式、缩放速度、平移时反向（方向键旋转步长是 SetRotateIncrement，见 grid_snap.md）
    Modeling      实体内核（已有）
    Alerts        AlerterSettings：哪些提示弹出来、哪些只写在命令行
OptionsExport / OptionsImport             程序设置存成一个文件 / 从文件读回（不含窗口位置、最近文件）
```

| 情况 | 行为 |
|---|---|
| 文件设置改了 | 进撤销（一步），文件标为已修改；单位改动沿用现在状态栏的做法（问缩放还是不缩放） |
| 程序设置改了 | 马上生效，不进撤销，不改文件 |
| 文件设置存在哪 | 3dm 里本来就有的设置（单位、公差、网格精度、注释比例、备注、地理位置）存在 openNURBS 对应的地方，Rhino 打开看到同样的值 |
| 导入设置时版本不同 | 认识的项照读，不认识的跳过，命令行列出跳过了几项 |
