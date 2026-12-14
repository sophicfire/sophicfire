# 图块（Block、Insert 成图块、BlockManager、BlockEdit 等）

> 内部 ID：`edit.block`、`edit.block_edit`、`edit.block_manager`、`edit.block_instances`、`edit.add_objects_to_block`、`edit.block_reset_scale`、`select.sel_block_instance`、`edit.sel_block_instance_named`、`tools.create_unique_block`、`edit.mirrored_block_instances`、`analyze.sel_mirrored_blocks`
> 入口：Edit > Blocks；Blocks 工具栏；右侧面板栏新增 Blocks 面板；命令行

## 流程

```text
Block                 选物体，回车；点基点；输入名字      → 选中的物体换成一个图块实例，定义里存一份
Insert（扩展）        选项 As=Block：把整个 .3dm 当成一个图块定义插入；也可以选已有的图块名插入
BlockEdit             选一个实例 → 进入编辑：其它物体变淡，定义里的物体可以改，点“完成”后所有实例一起变
AddObjectsToBlock     选一个实例，再选要加进去的物体
BlockManager          打开 Blocks 面板（定义列表：名字、实例数、缩略图；改名、删除、选中实例、插入）
BlockInstances        选一个定义（或实例），把它所有实例选中并报数
BlockResetScale       选实例：去掉缩放，留下位置和转角
SelBlockInstance      选所有图块实例
SelBlockInstanceNamed 按名字选（列表）
CreateUniqueBlock     选实例：复制它的定义成一个新名字，只这个实例用新的（改它不影响别的）
MirroredBlockInstances / SelMirroredBlocks   选出被镜像过的实例（变换的行列式为负）
Explode（扩展）       实例炸开成普通物体（嵌套的炸一层）
```

| 情况 | 行为 |
|---|---|
| 显示 | 实例按自己的变换画出定义里的物体；嵌套图块逐层画；线框、着色、各显示模式都和普通物体一样 |
| 选择 | 点到定义里任一物体即选中整个实例；框选看整个实例 |
| 颜色和图层 | 定义里物体“按父物体”的颜色跟实例所在图层走，其它的保持自己的 |
| 变换 | Move、Rotate、Scale、Mirror 等只改实例的变换，不动定义 |
| 捕捉 | 端点、中点等能捕到实例里的几何 |
| 文件 | 读写 .3dm 里的图块定义和实例（包括嵌套），Rhino 打开后是同样的图块 |
| 链接图块（引用外部文件） | 读进来显示；不提供“更新链接” |
| 撤销 | 每个命令一步；BlockEdit 整个编辑过程一步。编辑中撤销只撤编辑里做的；撤到开始那一步后再撤一次就退出编辑，和 `BlockEditClose Discard` 一样（编辑用的副本去掉，图块和实例照旧，不能重做回去） |
