# ShowEdges（显示外露边、非流形边）

> 内部 ID：`analyze.show_edges`
> 入口：Analyze 菜单；左边工具栏里布局原有的位置（Edge Tools）；Surface Tools / Solid Tools 标签里原有的位置；命令行

## 流程

```text
ShowEdges
  选曲面、多重曲面、网格（可以先选），回车
    命令行选项：EdgeType=Naked（Naked：外露边 / NonManifold：三个面以上共用的边 / All：所有边）
              Zoom（缩放到下一条要看的边，再点下一条）
  → 选中的边在所有视口里用醒目的颜色加粗显示，外露边的两端各一个点
    命令行：“12 naked edges (total length 35.4 mm) on 2 objects.”
  回车或 Esc 结束，高亮消失
```

| 情况 | 行为 |
|---|---|
| 颜色 | 外露边：品红；非流形边：橙；All 时普通的边：蓝 |
| 线宽 | 比物体的线粗一些，在着色模式下也能看见（画在面的前面） |
| Zoom | 每点一次缩放到下一条（或下一组相连的）外露边，命令行写 “Edge 3 of 12, 0.42 mm long.” |
| 没有这种边 | 命令行说 “No naked edges: the objects are closed.” |
| 网格 | 外露边：只属于一个三角形 / 四边形的网格边；非流形：三个以上面共用的 |
| 很短的边 | 也一样显示；两端的点让很短的缝也看得见 |
| 撤销 | 不改物体，不进撤销记录 |
