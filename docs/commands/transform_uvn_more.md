# 变换补充（沿曲面 UVN 移点、按边对齐曲线、定长编辑曲线、不等比缩放、Splop、漩涡）

> 内部 ID：`transform.move_uvn`、`transform.nudge_uvn`、`transform.orient_crv_to_edge`、`transform.fixed_length_crv_edit`、`transform.scale_nu`、`transform.splop`、`transform.maelstrom`
> 命令：`MoveUVN`、`NudgeUVN`、`OrientCrvToEdge`、`FixedLengthCrvEdit`、`ScaleNU`、`Splop`、`Maelstrom`
> 入口：Transform 菜单；Transform 标签；命令行

## 流程

```text
MoveUVN             选曲面或曲线的控制点 → 一个小浮动窗口：U、V、N 三个滑块 + 步长；拖滑块，点沿曲面的 U、V、法线方向移动
                    （曲线：切线、法线、副法线）；松开为一步
NudgeUVN            同上，用快捷键：Alt+方向键沿 U / V，Alt+PageUp/PageDown 沿 N，步长同 Nudge
OrientCrvToEdge     选曲线 → 选一条曲面的边 → 沿边移动光标，曲线跟着垂直于边摆放（预览）→ 点一下放一份，可以连放几份
FixedLengthCrvEdit  选曲线 → 显示控制点 → 拖一个点，别的点跟着调整，曲线总长保持不变（预览里显示长度）
ScaleNU             选物体 → 基点 → X、Y、Z 三个比例（命令行依次输入）→ 不等比缩放（Scale3D 的直接输入版）
Splop               选物体 → 选参考球（或点两点定一个参考圆）→ 选目标曲面 → 在曲面上点一下：物体贴到那里，
                    按曲面法线立起来；选项 Copy、Rigid、Scale、Rotate（放下前拖动调）
Maelstrom           选物体 → 圆心 → 半径 → 角度 → 绕中心旋转，越近中心转得越多（半径外不动）
```

| 情况 | 行为 |
|---|---|
| MoveUVN 选了不同曲面上的点 | 每个点按它自己那张面的 UVN |
| FixedLengthCrvEdit 拖到长度保不住的位置 | 停在能保持的最近位置 |
| 撤销 | 每次移动 / 放置一步 |
