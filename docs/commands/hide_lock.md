# Hide / Show / Lock / Unlock（隐藏、显示、锁定、解锁物体）

> 内部 ID：`edit.hide`、`edit.show`、`edit.show`、`edit.show_selected`、`edit.lock`、`edit.unlock`、`edit.unlock`、`edit.unlock_selected`、`edit.hide_swap`、`edit.isolate`、`edit.unisolate`
> 入口：Visibility 标签；Edit > Visibility 菜单；命令行

## 命令

| 命令 | 做什么 |
|---|---|
| Hide | 把选中的物体藏起来（没选就先让你选） |
| Show | 所有藏起来的物体重新显示，并且被选中（方便再藏回去） |
| ShowSelected | 只把一部分藏起来的显示出来：藏起来的物体临时显示出来供你挑，选好回车 |
| HideSwap | 藏起来的显示，显示的藏起来 |
| Lock | 把选中的物体锁住：看得见、能捕捉，但选不中、改不了，画成浅灰色 |
| Unlock | 所有锁住的物体解锁，并且被选中 |
| UnlockSelected | 只解锁一部分：锁住的物体临时可选，挑好回车 |

| 情况 | 行为 |
|---|---|
| 藏起来的物体 | 不画、不能选、不能捕捉；ZoomExtents 不算它们 |
| 和图层的关系 | 物体自己的隐藏 / 锁定和图层的开关、锁定各管各的：图层关着时物体照样看不见 |
| 存文件 | 隐藏、锁定状态存进 .3dm，Rhino 打开也是隐藏 / 锁定的 |
| 撤销 | 每个命令一步撤销 |
