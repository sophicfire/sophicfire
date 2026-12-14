# ExtractIsocurve、ExtractWireframe（取结构线、取线框）

> 内部 ID：`curve.extract_isocurve`、`curve.extract_wireframe`
> 入口：Curve From Object 子工具栏（第 6、7 个按钮，左侧栏和 Curve Tools 标签里各一份）；Curve 菜单 Curve From Objects 下；命令行

## 流程

```text
ExtractIsocurve
  点曲面（或多重曲面的一个面）上的一个位置（选项：Direction=U / V / Both，Toggle 切换 U、V）
    → 预览：经过光标的参数线跟着光标走
  点一下就取一条（Both 时两条），可以接着点，回车结束

ExtractWireframe
  选物体，回车
    → 每个物体显示出来的线都复制成曲线
```

| 情况 | 行为 |
|---|---|
| 方向 | U：沿 U 方向走的那条线（V 不变）；V 反过来；Both：两条都取 |
| 修剪过的面 | 只取落在面内的部分；一条参数线被洞或缺口切成几段，就是几条曲线 |
| 吸附 | 点的位置可以用物体锁点（例如锁到曲面上已有曲线的端点），取经过那一点的参数线 |
| 预览 | 光标下的面亮显，参数线按当前方向跟着光标；离开曲面时没有预览 |
| ExtractWireframe 的内容 | 曲面、多重曲面：所有边（相邻面共用的边只出一条）加上结构线（和显示的一样）；曲线：复制一份；点：复制；网格：不处理，提示 |
| 结果 | 放在当前图层，命令结束后选中新曲线 |
| 撤销、Esc | ExtractIsocurve 已取的线一步撤销；Esc 结束，已取的保留（和 Rhino 的连续取一致） |
