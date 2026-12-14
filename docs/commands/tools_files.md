# 命令历史、重复、清理、另存副本、读命令文件、救援文件、重置（CommandHistory、Repeat、Purge、SaveACopy、ReadCommandFile、Rescue3dmFile、Reset）

> 内部 ID：`tools.command_history`、`tools.repeat`、`tools.purge`、`tools.save_acopy`、`tools.read_command_file`、`tools.rescue3dm_file`、`tools.reset`
> 入口：Tools 菜单；File 菜单（SaveACopy、Rescue）；命令行

## 流程

```text
CommandHistory   一个窗口：本次的全部命令行文字（可滚动、搜索、复制、存成 .txt）
Repeat           切换：一个命令结束后自动再开始一次（Esc 结束）；状态栏显示“重复”
Purge            选项：Layers、BlockDefinitions、Materials、Linetypes、DimensionStyles（每项 Yes/No）→ 回车：
                 删掉没被任何物体用到的那些，报告每类删了几个
SaveACopy        选文件名 → 存一个副本（当前文件名不变，不算“已保存”）
ReadCommandFile  选 .txt 文件 → 一行一个命令（带选项，与在命令行输入一样）逐行执行；出错的一行停下并报告行号
Rescue3dmFile    选 3dm 文件 → 跳过读不出的部分，能读的物体都导入当前文件，报告救出几个、丢了几个
Reset            确认后：窗口布局、工具栏、选项回到默认（不动文件和物体）
```

| 情况 | 行为 |
|---|---|
| Purge 当前图层没有物体 | 当前图层不删 |
| 撤销 | Purge、Rescue 各一步；其他不算 |
