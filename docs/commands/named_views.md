# 命名视图（NamedView）和命名构造平面面板

> 内部 ID：`view.named_view`、`view.named_viewspanel`、`view.named_cplane`
> 入口：View > Set View > Named Views；Set View 工具栏；CPlanes 工具栏的命名构造平面面板按钮；命令行

## 流程

```text
NamedView
  Save    名字 <View 01>      → 当前视口的视角（相机、目标、镜头、平行或透视）存起来
  Restore 选名字              → 当前视口换成那个视角（平滑过渡 0.3 秒，可关）
  Delete / Rename
面板（Named Views）：列表，每行一个小缩略图和名字；双击恢复到当前视口；右键：Restore、Update（用当前视角覆盖）、Rename、Delete
命名构造平面面板：同样的列表，双击恢复；Import 从另一个 3dm 读入命名构造平面
```

| 情况 | 行为 |
|---|---|
| 存进文件 | 写进 3dm 的命名视图表（Rhino 读得出来）；读 Rhino 文件时也读进来 |
| 缩略图 | 存的时候截一张小图（存在文件里，打开时显示） |
| 恢复到哪 | 当前视口；视口是 Top 等平行视图、存的是透视时，换成透视 |
| 同名 | 问是否替换 |
| 撤销 | 视角的改变进视图历史（UndoView 可回）；存、删进模型撤销 |
| 控制通道 | 加一个 `view named <名字>`，AI 能按名字恢复视角再截图 |
