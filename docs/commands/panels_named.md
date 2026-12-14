# 命名选择、命名位置、快照、备注、线型、文档文字、窗口布局（面板和窗口）

> 内部 ID：`window.named_selections`、`window.named_position`、`window.snapshots`、`window.notes`、`window.linetypes`、`window.document_text`、`window.save_window_layout`、`window.window_layout`、`window.show_object_snaps_under_cursor`、`window.notifications`
> 命令：`NamedSelections`、`NamedPosition`、`Snapshots`、`Notes`、`Linetypes`、`DocumentText`、`SaveWindowLayout`、`WindowLayout`、`ShowObjectSnapsUnderCursor`、`Notifications`
> 入口：右侧面板栏；Window 菜单；命令行

## 流程

```text
NamedSelections  面板：保存当前选择（名字）、选中（替换 / 加选）、改名、删除、更新为当前选择
NamedPosition    面板：保存选中物体的当前位置（名字）、恢复（物体回到那组位置）、更新、删除
Snapshots        面板：保存快照（勾选包含：图层、视图、物体位置、显示模式、选择、命名视图……）、恢复、更新、删除；动画切换（可选）
Notes            面板：文件的备注文字（存进 3dm，Rhino 的 Notes 也能看）；可设“打开文件时显示”
Linetypes        面板：线型列表、新建（虚线段长度）、改名、删除、设比例；物体属性里可选
DocumentText     面板：文件里的文本字段（键 = 值，用在文字和标注的 %<...>% 里）
SaveWindowLayout 存当前窗口的面板、工具栏、视图排法（名字）
WindowLayout     切到一个存过的窗口布局
ShowObjectSnapsUnderCursor  切换：光标旁显示当前能捕捉到的类型
Notifications    面板：最近的提示（命令行之外的通知，如文件被外部修改、自动保存）
```

| 情况 | 行为 |
|---|---|
| 命名选择里的物体被删了 | 选中时跳过，提示少了几个 |
| 快照恢复时有物体已不在 | 跳过，提示 |
| 撤销 | 恢复命名位置、快照各一步；保存不是 |
