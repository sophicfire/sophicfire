# 功能卡（第 32 批 32D）：Slot 长圆孔、长圆槽

> 内部 ID：`solid.slot`
> 入口：Solid Tools 工具栏（上方和左边栏）孔按钮之后；Solid > Solid Edit Tools > Holes 菜单末尾；命令行 `Slot`

## 流程

```text
Slot  ( Length=30 Width=8 Depth=Through Angle=0 )
  长圆孔的中心：点在实体的面上 → 沿面的内法线开孔（Depth 深，或 Through 打穿）；每点一下开一条，各自一步撤销。
  点在实体外（或输入坐标）→ 在工作平面上画长圆孔的轮廓（一条封闭曲线），中心在那里。
  回车结束。
```

- **Length**：整条长（两头半圆的外端之间），**Width**：宽（= 两头半圆的直径）。Length = Width 时就是一个圆孔；Length 不能小于 Width。
- **Depth**：`Through`（打穿）或一个深度。
- **Angle**：长度方向和工作平面 X 轴的夹角（度）。开在侧面时，X 轴投到那个面上（投不上时用 Y、Z），和 RoundHole、PlaceHole 放孔的方向一样。
- 经 MCP：`run_command "Slot Length=30 Width=8 Depth=Through Angle=0"`，然后 `send_input click=[x,y,z]` 或 `part={"id":…, "face":…}`（面的中间），最后 `key=Enter`。

## 各种情况

| 情况 | 行为 |
|---|---|
| 点到实体的面 | 开孔；开不出（没切到东西、切成两块）时说明原因，物体不改 |
| 点到开放的曲面 | “长圆孔开在封闭的实体上” |
| 点在实体外 / 输入坐标 | 画轮廓曲线，留着选中 |
| Length < Width | 拒收，说明 |
