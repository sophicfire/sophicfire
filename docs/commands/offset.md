# Offset（曲线偏移）

> 内部 ID：`curve.offset`、`curve.offset_multiple`
> 入口：Curve Tools 标签的 Offset 按钮；Curve > Offset > Offset Curve；命令行 `Offset`

## 流程

```text
Offset
  选择要偏移的曲线（可以先选）
  点一下偏移到哪一侧（选项：Distance=1、Corner=Sharp、ThroughPoint、BothSides=No）
    → 预览：偏移结果跟着光标在哪一侧变
  点一下：生成偏移曲线，命令结束
```

| 情况 | 行为 |
|---|---|
| 偏移在哪个平面里 | 曲线自己所在的平面；直线（自己定不出平面）用当前构造平面 |
| 偏移到哪一侧 | 光标在曲线的哪一侧，就偏到哪一侧；闭合曲线就是往里或往外 |
| `Distance` | 输入距离；会记住，下次 Offset 还是这个距离 |
| 直接输入数字 | 作为距离，然后照样点一下定哪一侧 |
| `ThroughPoint` | 不用距离，偏移曲线经过点的那一点 |
| `BothSides` | 两侧各偏一条 |
| `Corner` | 拐角怎么接：Sharp（延长成尖角，默认）或 Round（用圆弧接） |
| 往里偏得太多 | 偏移后自己打结的部分（小于偏移距离的细节）剪掉；整个收没了就提示，不生成 |
| 放置 | 和原曲线同一图层；原曲线不变；新曲线被选中 |
| Esc | 取消，不生成对象 |
| 撤销 | 一步撤销 |
