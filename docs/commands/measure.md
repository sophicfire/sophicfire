# 测量（Length、Distance、Angle、Area、Volume）

> 内部 ID：`analyze.length`、`analyze.distance`、`analyze.angle`、`analyze.area`、`analyze.volume`
> 入口：Analyze 菜单（Length、Distance、Angle；Mass Properties 下的 Area、Volume）；左侧栏 Analyze、Mass Properties 两个弹出工具栏；命令行

## 五个命令

```text
Length    选曲线或曲面的边（可以多选，可以框选边），回车 → 报告长度（多条时报告每条和总和）
Distance  点第一个点，点第二个点 → 报告距离，以及 X、Y、Z 三个方向的差
Angle     点第一条线的两个端点，再点第二条线的两个端点 → 报告夹角（度）
Area      选曲面、多重曲面、网格、封闭的平面曲线（可以多选），回车 → 报告面积（多个时报告每个和总和）
Volume    选封闭的多重曲面、封闭的网格（可以多选），回车 → 报告体积（多个时报告每个和总和）
```

| 情况 | 行为 |
|---|---|
| 结果在哪 | 命令行一行，例如 `Length = 31.416 mm`；数字按模型的单位和显示精度（现在是毫米，3 位小数） |
| 点的时候 | Distance、Angle 用平常的点捕捉（端点、中点、圆心……）；第二个点时有一条橡皮筋线，并实时显示长度 |
| Angle | 两条线不需要相交；结果在 0°–180° 之间 |
| Area 的曲线 | 封闭的平面曲线按围住的面积算；开放的或不在一个平面上的曲线跳过，提示 |
| Volume 的物体 | 只算封闭的；开放的多重曲面、开放的网格跳过，并提示“N 个物体不封闭，没有算体积” |
| Area、Volume 的精度 | 精确地沿曲面积分（不是先变网格），结果后面附误差估计，例如 `Volume = 1000.000 mm³ (+/- 0.001)`；网格直接按三角形算，没有误差 |
| 选到不能量的物体 | 跳过，提示 |
| 撤销 | 这五个命令不改模型，不进撤销记录 |
