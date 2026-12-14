# 边和修剪的修补（重配修剪曲线、替换边、去掉微小的开放边、缩放到开放边）

> 内部 ID：`surface.refit_trim`、`surface.replace_edge`、`surface.remove_all_naked_micro_edges`、`surface.zoom_naked`、`surface.show_edges_off`、`surface.edge_tools`
> 命令：`RefitTrim`、`ReplaceEdge`、`RemoveAllNakedMicroEdges`、`ZoomNaked`、`ShowEdgesOff`、`EdgeTools`
> 入口：Analyze → Edge Tools；Surface Tools 标签的 Edge Tools 按钮（弹出一排）；命令行

## 流程

```text
ZoomNaked                  选多重曲面 → 视图依次缩放到每一处开放边（Enter / N 下一处，P 上一处，Esc 结束），当前那处高亮
ShowEdgesOff               关掉 ShowEdges 的高亮显示
RemoveAllNakedMicroEdges   选多重曲面 → 比 Tolerance（默认文件公差的 10 倍）短的开放边，并到相邻的边上；报告去掉了几条
RefitTrim                  选一个修剪过的面的边 → 把它的修剪曲线重新拟合（在面的参数空间里），让 3D 边和曲面贴合到公差内；
                           选项 Tolerance、DeleteInput
ReplaceEdge                选一个面的边 → 选一条曲线（要在那个面上或很近）→ 用这条曲线（投到面上）替换这条边
EdgeTools                  一个弹出工具栏：ShowEdges、ShowEdgesOff、SplitEdge、MergeEdge、JoinEdge、RebuildEdges、RefitTrim、
                           ReplaceEdge、ZoomNaked、RemoveAllNakedMicroEdges
```

| 情况 | 行为 |
|---|---|
| 微小边去掉后两侧的边能接上 | 顺便接上（同 JoinEdge） |
| ReplaceEdge 的曲线离面太远 | 拒绝并说出距离 |
| 撤销 | 每个命令一步 |
