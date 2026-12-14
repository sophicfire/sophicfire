# 捕捉补充（关闭捕捉、显示捕捉、投影捕捉、SmartTrack、捕捉锁定物体、捕捉网格和 SubD）

> 内部 ID：`tools.disable_osnap`、`tools.show_osnap`、`tools.project_osnap`、`tools.smart_track`、`tools.snap_to_locked`、`tools.snap_to_mesh_object`、`tools.snap_to_sub_dobject`
> 入口：状态栏 Osnap、SmartTrack；Osnap 面板的选项；命令行

## 流程

```text
DisableOsnap       切换：全部物体捕捉暂停（勾选不变），状态栏 Osnap 变灰；再按恢复
ShowOsnap          打开 / 关闭 Osnap 面板（勾选框那一排）
ProjectOsnap       切换：捕捉到的点投到当前工作平面上（Z 归零），状态栏显示 Project
SmartTrack         切换：鼠标停在一个捕捉点上片刻，这个点被“记住”（小白点）；之后画的时候显示过记住的点的水平、垂直、
                   延长线等参考线，光标靠近参考线或它们的交点就吸上去（Sketch 画线已有的推理线同一套）
SnapToMeshObject   切换：网格的顶点、边中点等也能被捕捉（默认能）
SnapToSubDObject   切换：SubD 的控制点、边也能被捕捉（默认能）
```

| 情况 | 行为 |
|---|---|
| 正在执行的命令里切换 | 立刻生效，不打断命令 |
| 退出程序 | 这些开关记住 |
| 撤销 | 都不是撤销步骤 |
