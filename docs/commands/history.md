# 构建历史（Record History、History、HistoryUpdate、HistoryPurge、选父 / 子物体）

> 内部 ID：`curve.history`、`curve.history_update`、`curve.history_purge`、`edit.sel_objects_with_history`、`edit.sel_children`、`edit.sel_parents`
> 命令：`History`、`HistoryUpdate`、`HistoryPurge`、`SelObjectsWithHistory`、`SelChildren`、`SelParents`
> 入口：状态栏 Record History；Tools 菜单 → History；Select 菜单；命令行

## 流程

```text
Record History（状态栏按钮）  按下：接下来一次支持历史的命令会记住它的输入（父物体）和选项；结果（子物体）知道怎么重做
                             右键：一直记录（Always）
History        选项：Record=Yes|No、Update=Yes|No（父物体改了子物体自动重做）、Lock=Yes|No（子物体不能单独编辑）、
               BrokenHistoryWarning=Yes|No
父物体改了    （移动控制点、移动、变换）→ 子物体按记住的输入和选项重做，替换原来的几何，ID 不变
子物体单独被改 → 它和父物体的历史断开（提示一次）
HistoryUpdate  选子物体 → 立即按父物体重做（Update=No 时用）
HistoryPurge   选物体 → 去掉它的历史（父、子关系），几何不变
SelObjectsWithHistory  选中所有带历史的物体
SelChildren / SelParents  选中当前选择的子物体 / 父物体
```

| 情况 | 行为 |
|---|---|
| 父物体被删除 | 子物体的历史断开，几何留着 |
| 重做失败（截面变得不能放样） | 子物体保持原样，命令行说明，历史留着（下次能成功时再更新） |
| 撤销 | 父物体的修改和子物体的重做是一步 |
