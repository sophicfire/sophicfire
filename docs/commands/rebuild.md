# Rebuild（重建曲线、曲面）

> 内部 ID：`edit.rebuild`
> 入口：Curve Tools 标签栏、Surface Tools 标签栏的 Rebuild（侧栏同一组也有）；Edit 菜单 Rebuild；命令行 `Rebuild`

## 流程

```text
Rebuild
  选择曲线或曲面（可先选；可以一次选多个），回车
  曲线：点数 <当前值>（选项：PointCount、Degree、DeleteInput=Yes、PreserveTangents=No）
  曲面：（选项：UPointCount、VPointCount、UDegree、VDegree、DeleteInput=Yes）
    → 预览：重建后的形状（蓝色）和新的控制点；命令行显示“最大偏差 x.xxx”（新形状离原形状最远多少）
  回车：生成
```

| 情况 | 行为 |
|---|---|
| 默认点数、阶数 | 取第一个选中物体现在的点数和阶数（直线、圆弧这类先按 NURBS 形式算；点数至少是阶数 + 1） |
| 曲线的重建 | 一条新曲线：点数、阶数照设定，节点均匀分布；两端点和原曲线的端点重合；闭合曲线仍闭合 |
| `PreserveTangents=Yes` | 两端的切线方向也和原曲线一致 |
| 多段线、多段曲线 | 重建成一条光滑的曲线（拐角会被抹圆，偏差会显示出来） |
| 曲面的重建 | u、v 两个方向分别按设定的点数、阶数重建；四条边仍在原来的边上（在偏差以内） |
| 修剪过的曲面 | 重建底下的曲面，保留原来的修剪（洞还在） |
| 多重曲面 | 不能整体重建，提示（可以先 ExtractSrf 取出面） |
| `DeleteInput=Yes`（默认） | 原物体被替换（同一个物体、图层、组）；No 时原物体保留，新物体放在原图层 |
| 结果 | 命令结束后选中；一步撤销；命令行报告每个物体的最大偏差 |
