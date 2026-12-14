# WhereIs（命令的按钮在哪，圈出来）

> 内部 ID：`tools.where_is`
> 入口：命令行 `WhereIs`；命令行输入框旁边一个小放大镜按钮；Help 菜单

## 流程

```text
WhereIs
  输入命令名（有自动补全，和平时输入命令一样；也可以先输入再按放大镜按钮）
  → 命令行列出它所有的位置，每个一行，编了号：
      1  Menu: Analyze > Mass Properties > Area Centroid
      2  Toolbar: left toolbar > Dir ▸ Analyze > AreaCentroid (left click)
      3  Toolbar: left toolbar > Dir ▸ Analyze > AreaCentroid ▸ Mass Properties > AreaCentroid (left click)
  → 自动指给你看第一个工具栏位置：
      依次打开要经过的标签、弹出栏，到那个按钮；
      按钮外面画一个闪动的红圈（约 4 秒，或者鼠标点一下别处就消失）；
      是右键时，红圈旁边写“右键”
  命令行选项：Next（看下一个位置）、Menu（打开菜单那一条，菜单项高亮）
  回车或 Esc 结束，打开的弹出栏收起
```

| 情况 | 行为 |
|---|---|
| 命令没有按钮，只有菜单 | 打开那个菜单，菜单项高亮（不点它） |
| 命令哪里都没有（只能输入） | 说 “AreaCentroid is only typed: it has no button or menu item.” |
| 输入的是部分名字 | 和命令行一样补全；有几个匹配时列出来让你选 |
| 在侧栏（Rhino 右边那列）里 | 也算一个位置，同样圈出来 |
| 圈的时候 | 不运行那个命令，只指位置 |

另外，**平时在命令行输入命令名时**，补全的下拉列表里每一项后面用浅灰色小字写它的第一个位置（例如 “AreaCentroid — Analyze ▸ Mass Properties”），不用另外运行 WhereIs 也能看到大概在哪。
