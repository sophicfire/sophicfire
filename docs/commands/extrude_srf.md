# ExtrudeSrf（把曲面挤出成实体）

> 内部 ID：`solid.extrude_srf`
> 入口：Solid Creation 子工具栏 ExtrudeSrf（以及它展开的 Extrude Solid 子工具栏里的 ExtrudeSrf）；Solid Tools 标签栏 ExtrudeSrf face（点多重曲面上的一个面来挤）；Solid 菜单 Extrude Surface > Straight；命令行 `ExtrudeSrf`

## 流程

```text
ExtrudeSrf
  选择要挤出的曲面、多重曲面（可先选），回车
  （Solid Tools 的按钮：改成点多重曲面上的面，可以点多个，再点一次取消）
  挤出距离（选项：Direction、BothSides=No、Solid=Yes、DeleteInput=No）
    → 预览：实体跟着光标变高；状态栏显示距离
  输入数字或点一下：生成实体，命令结束
```

| 情况 | 行为 |
|---|---|
| 挤出方向 | 平面曲面：沿它的法线（不论在哪个视图）；不是平面的曲面、多重曲面：当前视图构造平面的法线 |
| 输入数字 | 沿方向挤出这个距离；负数往反方向 |
| 点一下 | 光标在方向上的投影决定距离（可以用捕捉） |
| `BothSides=Yes` | 往两边各挤出同样的距离 |
| `Solid=Yes`（默认） | 原来的面、挤出后的面、所有侧面接成一个封闭的实体 |
| `Solid=No` | 只生成侧面（一圈“墙”），不带上下两面 |
| `DeleteInput=No`（默认） | 原曲面保留；Yes 时删掉原曲面 |
| 带洞的面 | 外圈和每个洞都生成侧面 → 带通孔的实体 |
| 多重曲面（例如 L 形的两个面） | 只在外露边上生成侧面；所有面一起挤 → 一个实体 |
| 点的是多重曲面上的一个面（Solid Tools 的按钮） | 只挤这个面，结果是**单独的一个新实体**；原物体不变（想合在一起再用 BooleanUnion） |
| 距离为 0 | 拒绝，继续等 |
| Esc | 取消，不生成 |
