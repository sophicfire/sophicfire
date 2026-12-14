# 图层工具（一个图层开 / 关、复制图层、锁定其余、图层状态）

> 内部 ID：`edit.layer`、`edit.dup_layer`、`edit.one_layer_on`、`edit.one_layer_off`、`edit.isolate_lock`、`edit.unisolate_lock`、`edit.lock_swap`、`edit.highlight_object_layers`、`edit.layer_state_manager`
> 命令：`Layer`、`DupLayer`、`OneLayerOn`、`OneLayerOff`、`IsolateLock`、`UnisolateLock`、`LockSwap`、`HighlightObjectLayers`、`LayerStateManager`
> 入口：Edit 菜单 → Layers；右侧 Layers 面板的右键菜单；命令行

## 流程

```text
Layer                  打开 / 切到右侧的 Layers 面板（已经开着就把它带到前面）
DupLayer               选一个图层（面板里当前选中的，或命令行输入名字）→ 复制出“名字 副本”：同样的颜色、线型、开关、锁，
                       里面的物体也复制一份放进新图层；子图层一起复制
OneLayerOn             选一个图层 → 只开它（当前图层除外：当前图层不能关，会先把它设为当前）；其余全关
OneLayerOff            选一个图层 → 只关它
LockSwap               锁定的和没锁定的对调
HighlightObjectLayers  选物体 → 在图层面板里把它们所在的图层高亮、展开、滚到可见
LayerStateManager      一个小窗口：保存当前图层状态（名字）、恢复、删除、改名；存进文件
```

| 情况 | 行为 |
|---|---|
| OneLayerOn 选的是子图层 | 它的父图层也开着（不然看不见） |
| 物体已经锁定 | IsolateLock 不动它，UnisolateLock 也不解它（只解自己锁的） |
| 撤销 | 每个命令一步 |
