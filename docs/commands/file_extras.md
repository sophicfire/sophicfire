# Import、Insert、RevertToSaved、SaveSmall、ExportAll、Close / CloseAll

> 内部 ID：`file.import`、`file.insert`、`file.revert_to_saved`、`file.save_small`、`file.export_all`、`file.close`、`file.close_all`
> 入口：File 菜单；File、Standard 工具栏（Import 在 Open 的右键）；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| Import | 选文件（.3dm、.stl、.obj）：里面的物体放进当前模型，原位置；.3dm 的图层按名字合进来（同名的用现有的），导入的物体选中 |
| Insert | 选 .3dm 文件；点插入点；选项 Scale <1>、Rotation <0>：文件里的物体以文件原点为基点放到插入点，缩放、旋转后放进来（作为普通物体，不是图块），选中 |
| RevertToSaved | 问一次“放弃没存的改动？”，然后重新读入文件（没有存过文件时说明） |
| SaveSmall | 和 Save 一样（Sophicfire 的文件本来就不存显示网格和预览图，文件已经是最小的），命令历史里说明 |
| ExportAll | 和 Export 一样，但导出所有显示的物体（不用先选） |
| Close | 关当前窗口（有没存的改动先问） |
| CloseAll | 关所有窗口（每个有改动的都问；任何一个选“取消”就停下） |

| 情况 | 行为 |
|---|---|
| Import 的 STL / OBJ | 读成网格（OBJ 按其中的物体分成几个网格；只读几何，不读材质） |
| 单位 | 文件的单位和当前模型不同时，按比例换算，命令历史里说明 |
| 图层冲突 | 同名图层用现有的；颜色等以现有的为准 |
| 撤销 | Import、Insert 一步 |
