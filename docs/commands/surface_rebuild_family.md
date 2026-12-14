# RebuildUV、MakeUniformUV、ConvertToSingleSpans、FitSrf

> 内部 ID：`surface.rebuild_uv`、`surface.make_uniform_uv`、`surface.convert_to_single_spans`、`surface.fit_srf`
> 入口：Surface Tools 工具栏（RebuildUV 左键、MakeUniformUV 在 MakeUniform 右键）；Surface > Surface Edit Tools（Refit to Tolerance、Convert to Single Spans）；命令行

## 各个命令

| 命令 | 做什么 |
|---|---|
| RebuildUV | 选曲面；选方向 U / V / Both；输入点数（可加 / 减当前点数，`+2`、`-3`）；只在这个方向重建，另一个方向不动；阶数不变 |
| MakeUniformUV | 选曲面，选方向 U / V / Both；该方向节点改成均匀的（控制点不动，形状会稍变——和曲线的 MakeUniform 一样） |
| ConvertToSingleSpans | 选曲面；在每个内部节点处切开，成为由单跨曲面组成的多重曲面 |
| FitSrf | 选曲面；输入误差 <文件公差>；U、V 阶数 <3>；在误差内用尽量少的控制点重新拟合，报告最大偏差和新的点数 |

| 情况 | 行为 |
|---|---|
| 修剪过的曲面 | 都对底下的未修剪曲面做，修剪边界保留（边界落在新面上） |
| 多重曲面 | 逐个面做（ConvertToSingleSpans 结果合成一个多重曲面） |
| 原物体 | 替换（DeleteInput 默认是） |
| 预览 | RebuildUV、FitSrf 在回车前显示新面的控制点和最大偏差 |
| 撤销 | 一步 |
