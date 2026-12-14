# 按形状状态选择（选择第三批：闭合 / 开放、平面、修剪、短曲线）

> 入口：顶部 Select 标签上对应的按钮；左边工具栏里布局原有的位置；Edit > Select Objects 菜单；命令行

## 各命令做什么

| 命令 | 选中什么 |
|---|---|
| SelClosedCrv | 闭合的曲线（圆、闭合的多段线、首尾相接的自由曲线） |
| SelOpenCrv | 开放的曲线 |
| SelPlanarCrv | 平面曲线（所有点在一个平面内，包括直线） |
| SelShortCrv | 比输入长度短的曲线（先问长度） |
| SelClosedSrf | 自己封闭的单张曲面（球、椭球、环面这类，一张面就围成实体） |
| SelOpenSrf | 不封闭的单张曲面 |
| SelPlanarSrf | 平的单张曲面（修剪过的平面也算） |
| SelTrimmedSrf | 修剪过的单张曲面（边界不是曲面原来的四条边，或者有洞） |
| SelUntrimmedSrf | 没修剪过的单张曲面 |
| SelClosedPolysrf | 封闭的多重曲面（实体） |
| SelOpenPolysrf | 有外露边的多重曲面 |
| SelClosedMesh | 封闭的网格 |
| SelOpenMesh | 有破洞（外露边）的网格 |

**SelShortCrv 的流程：**

```text
SelShortCrv
  → 选中比它短的曲线
```

| 情况 | 行为（和前两批一样） |
|---|---|
| 隐藏的、锁定的、图层关掉或锁上的 | 不选 |
| 已经选中的 | 保留，加上新的 |
| 一个也没有 | 命令行说“没有找到”，选择不变 |
| 撤销 | 选择不进撤销记录 |
| 选中以后 | 命令行说选中了几个 |
