# Boolean2Objects（两个实体，看着结果挑一种布尔）

> 内部 ID：`solid.boolean2_objects`
> 入口：顶部 Solid Tools 标签 BooleanSplit 按钮的右键；左边工具栏里布局原有的位置；Solid 菜单；命令行

## 流程

```text
Boolean2Objects
  选第一个实体
  选第二个实体
  → 视口里高亮显示当前这种结果；命令行显示是哪一种
  在视口里点一下（或输入 Next）：换下一种
    命令行选项：Result=Union（直接选：Union / AMinusB / BMinusA / Intersection / Split）
              DeleteInput=Yes
  回车：用当前这种
```

| 结果 | 内容 |
|---|---|
| Union | 合成一个 |
| AMinusB | 第一个减去第二个 |
| BMinusA | 第二个减去第一个 |
| Intersection | 两个共有的部分 |
| Split | 切成三部分各自成实体：只属于第一个的、只属于第二个的、共有的 |

| 情况 | 行为 |
|---|---|
| 两个实体不碰 | 提示，不做 |
| 某一种算不出来 | 跳过它，命令行说一声 |
| 撤销 | 一步撤销 |
| Esc | 什么也不改 |
