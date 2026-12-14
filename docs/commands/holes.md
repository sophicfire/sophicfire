# 开孔（RoundHole、MakeHole）

> 内部 ID：`solid.round_hole`、`solid.make_hole`、`solid.place_hole`
> 入口：Solid Tools 标签的 RoundHole、Make hole 按钮；Solid 菜单；命令行

## 流程

```text
RoundHole
  选实体
  在实体的面上点孔的中心（可以点几个，回车结束）
                Depth（深度，默认 Through 打通；也可以输数字，打盲孔）
                Direction（默认沿点到的那个面的法线往里；可以选 CPlane 的 Z）
  → 每点一下打一个孔，立刻看到结果

MakeHole
  选一条或几条封闭的平面曲线（孔的形状）
  选实体
    命令行选项：Depth（默认 Through；或数字）
                Direction（默认沿曲线所在平面的法线；先往实体那边）
  → 曲线沿方向扫过去，从实体里挖掉
```

| 情况 | 行为 |
|---|---|
| 点的位置 | 吸到实体表面上；点的不是这个实体的面就提示，再点 |
| 打通（Through） | 孔一直穿出实体另一面，长度自动算 |
| 盲孔（数字） | 从表面往里挖这么深，孔底是平的 |
| 孔落在实体外面、什么都没挖到 | 提示，不改 |
| 曲面的面（圆柱侧面上打孔） | 也可以：方向用点到位置的法线 |
| MakeHole 的曲线不封闭或不是平的 | 提示，跳过这条 |
| 结果 | 还是一个封闭实体，原物体被替换 |
| 撤销 | RoundHole 每个孔一步；MakeHole 一步。AI（MCP）或脚本驱动时，RoundHole 一次跑下来的几个孔合成一步（卡 39M2c） |
| 预览 | RoundHole 鼠标移动时在面上显示孔的圆 |
