# MoveUntrimmedEdge（挪边，旁边的面跟着拉）

> 内部 ID：`solid.move_untrimmed_edge`
> 入口：顶部 Solid Tools 标签 MoveEdge 按钮的右键；左边工具栏里布局原有的位置；Solid 菜单；命令行

## 流程

和 MoveEdge 完全一样：

```text
MoveUntrimmedEdge
  在实体上点要挪的边（可以点几条、框选），回车
  移动的起点 → 终点（没锁到点时停在起点的高度）
  → 边的端点挪过去，碰到这些端点的面重新做
```
