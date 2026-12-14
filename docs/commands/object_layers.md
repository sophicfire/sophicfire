# ChangeLayer、ChangeToCurrentLayer、CopyToLayer、MatchLayer、SetLayerToObject（物体和图层）

> 内部 ID：`edit.change_layer`、`edit.change_to_current_layer`、`edit.copy_to_layer`、`edit.match_layer`、`edit.set_layer_to_object`
> 入口：Edit > Layers 子菜单；Layer 工具栏对应按钮（布局原有的位置）；命令行同名

## 流程

```text
ChangeLayer
  选物体，回车
  图层名（输入名字；列出现有图层供选；New 选项：新建一个）
  → 物体挪到那个图层
ChangeToCurrentLayer
  选物体，回车 → 挪到当前图层
CopyToLayer
  选物体，回车；图层名 → 复制一份放到那个图层（原物体不动），选中复制的
MatchLayer
  选要改的物体，回车；点参考物体 → 挪到参考物体的图层
SetLayerToObject
  点一个物体 → 当前图层设为它的图层
```

| 情况 | 行为 |
|---|---|
| 图层名 | 不区分大小写；子图层用“父::子”的全名，也接受唯一的短名；不存在时说明（或用 New 新建） |
| 选图层 | 命令行列出图层（编号和名字），输入编号也可以；界面上以后可以换成弹出列表 |
| 锁定、隐藏的图层 | 物体挪过去后照规则变成锁定/隐藏显示（并说一声） |
| 结果 | 物体保持选中（CopyToLayer 选中新的）；图层面板同步刷新 |
| 撤销 | 一步（SetLayerToObject 改当前图层，不进撤销，和图层面板一致） |
