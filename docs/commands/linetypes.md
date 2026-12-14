# 线型（SetLinetype、图层线型、虚线显示）

> 内部 ID：`drafting.set_linetype`、`drafting.togglelinetypedisplay`
> 入口：Drafting 标签的 SetLinetype 按钮和线型显示开关；图层面板；命令行

## 流程

```text
SetLinetype
  选物体（已经选好的直接用），回车
  命令行选项列出线型：ByLayer（跟图层，默认）/ Continuous / Dashed / Hidden / Center / Dots / DashDot / Border
    点一个 → 选中物体都用这个线型

图层面板
  每个图层多一栏“线型”，点一下弹出同样的列表，选了就改这个图层的线型

线型显示开关（Togglelinetypedisplay）
  开（默认）：按线型画虚线；关：全部画实线（复杂图纸看得快）
```

| 情况 | 行为 |
|---|---|
| 线型从哪里来 | 物体自己设了就用自己的；ByLayer 时用图层的；图层没设是 Continuous（实线） |
| 虚线的长短 | 按屏幕上的像素长度画（像 Rhino 默认的样子），缩放视图时虚线的疏密不变 |
| 哪些东西画虚线 | 曲线、曲面的边和结构线、尺寸和引线的线；网格线、点、文字不画虚线 |
| Shaded 里 | 一样按线型画 |
| 选中时 | 选中色，仍按线型画 |
| 存盘、打开 | 写进 3dm 的线型表，图层和物体指向它（Rhino 打开是同样的线型）；读 Rhino 文件时，图层和物体的线型照样显示，存回去不丢 |
| 撤销 | 改物体线型、改图层线型都能一步撤销 |
| Make2D | Hidden 层默认用 Hidden 线型 |
