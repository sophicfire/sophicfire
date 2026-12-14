# 点云（显示、选中，PointCloud、SelPtCloud、ReducePointCloud）

> 内部 ID：`curve.point_cloud`、`select.sel_pt_cloud`、`curve.reduce_point_cloud`
> 入口：布局原有的位置（WhereIs 可以看到）；命令行

## 流程

### 显示和选中（不是命令，点云本来就该这样）

| 情况 | 行为 |
|---|---|
| 画 | 每个点一个小方点（比点物体小，2 像素），用物体 / 图层的颜色；点云自己带每点颜色时用它的颜色 |
| 很多点 | 一百万个点也要能转视图不卡：点一次性交给显卡画 |
| 单击选中 | 点到任何一个点就选中整个点云 |
| 框选 | 窗选：所有点都在框里才选中；交叉选：有一个点在框里就选中 |
| 选中的样子 | 整个点云变成选中的黄色 |
| 移动、复制、旋转、缩放、镜像、删除、隐藏、锁定、改图层、改颜色 | 和别的物体一样 |
| 捕捉 | 捕捉到最近的那个点（Point 捕捉） |
| 打开文件 | 不再说点云 “cannot be shown” |

### PointCloud（把点变成点云 / 把点云拆回点）

```text
PointCloud
  选点物体和点云（可以先选），回车
  → 合成一个点云（原来的点物体删掉）
  选项：Explode=No（Yes：反过来，把选中的点云拆成一个个点物体）
  → “Point cloud of 240 points made from 240 points.”
```

### SelPtCloud

```text
SelPtCloud → 选中所有看得见的点云
```

### ReducePointCloud（点太多时减少）

```text
ReducePointCloud
  选点云，回车
  选项：Keep=50（留下百分之几）或 Spacing=0.5（点和点至少隔多远）
  → 均匀地去掉一部分点；“120000 points reduced to 60000.”
```

| 情况 | 行为 |
|---|---|
| Keep | 按空间均匀地留（不是随机，也不是只留前面的） |
| Spacing | 保证留下的任意两点之间不近于这个距离 |
| 撤销 | PointCloud、ReducePointCloud 一步撤销 |
