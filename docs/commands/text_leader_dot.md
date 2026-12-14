# Text、Leader、Dot（注释文字、引线、文字点）

> 内部 ID：`drafting.text`、`drafting.text.single_line`、`drafting.leader`、`drafting.dot`
> 入口：Drafting 标签和 Dimension 子工具栏的 Text、Leader、Dot 按钮；Dimension 菜单；命令行

## 流程

```text
Text
  点放置的位置（文字左下角，在当前构造平面上）
  弹出小窗口：输入文字（可多行）、字高（默认按标注样式 2.5）
  确定后生成；右键 Single line：在命令行里输入一行字，不弹窗口

Leader
  点箭头指着的地方，再点一个或几个折点，回车
  输入文字（命令行，一行）
    → 一条带箭头的折线，末端接水平线和文字

Dot
  点位置，输入文字（命令行）
    → 一个圆角小方框，里面是文字；无论怎么缩放视图，框和字在屏幕上大小不变
```

| 情况 | 行为 |
|---|---|
| 字体 | 标注样式的字体（Sophicfire 样式用系统的无衬线字体）；中文正常显示 |
| Text、Leader 的大小 | 和尺寸一样按模型单位，字躺在构造平面里，视图斜着看会透视缩短 |
| Dot 的大小 | 按屏幕像素固定（像标签贴在点上），总是正对屏幕；被物体挡住时也显示（和 Rhino 的 Dot 一样） |
| 选中、移动、复制、删除、隐藏、撤销、图层 | 和其他物体一样 |
| 存盘、打开 | 存成 Rhino 的 Text、Leader、TextDot；打开 Rhino 做的文件时这三种也显示 |
| 空文字 | 不生成 |
