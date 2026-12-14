# 控制线和比例分析（给 AI 读懂设计）

> 内部 ID：`analyze.proportions`
> 命令：`Proportions`、`run_code`、`dn.proportions`、`proportion.analyze`、`proportion.lines`

## 命令

```
Proportions [Mode=Analyze|Generate|Systems] [Systems=All|golden,root2,...] [Style=classical] [View=Front|...|CPlane]
            [Tolerance=1] [Trials=200] [Grade=Auto|1..8] [Rects=kind:x0,y0,x1,y1;...] [Building=<风格>]
            [Draw=Yes|No] [Diagram=Show|No|<文件>] [Output=Text|Json]
            [System=golden] [Width=] [Height=] [Levels=] [At=x,y,z] [Example=Gothic|Classical]
```

- 选项和命令名写在一行时，选完自动回车（`run_command` 一行跑完）；`Mode=Generate` 不要在后面再写点（用 `At=`）。
- 选项在程序运行期间记住（`Rects`、`Building`、`Example`、`At` 每次清空）。
- `Rects` 里用 `;` 分隔，种类可省（`part`），`point:x,y` 是关键点，`名字=种类:…` 给名字。
- 例子（command_guides 里能跑的那个）：

```
Proportions Mode=Analyze Rects=outline:0,0,16180,10000;bay:0,0,4739,10000;bay:4739,0,11441,10000;bay:11441,0,16180,10000;opening:1500,2000,2500,3414;opening:13680,2000,14680,3414 Systems=All Tolerance=1 Trials=100 Draw=Yes Diagram=No Output=Text
Proportions Example=Classical Output=Json Diagram=/tmp/classical.png
Proportions Mode=Generate System=ad-quadratum Width=30000 Height=30000 Levels=4
Proportions Example=Gothic Width=30000
```

## 脚本和节点

```js
dn.proportions.systems();                       // [{id, name, name_zh, family, summary, aliases, ratios}]
dn.proportions.system('cai-fen');               // 原始数据，加上 fen（每等一分、一材的米数）；人体级数加上 terms
const a = dn.proportions.analyze({rects: [{kind: 'outline', x0: 0, y0: 0, x1: 16180, y1: 10000}, [2000, 2000, 3000, 3414]],
                                  systems: 'all', style: 'classical', tolerance: 1, trials: 200, draw: false, svg: false});
// 或 {objects: [id, ...], view: 'front'}、{text: 'outline:0,0,10,6;opening:1,1,2,3'}、{building: {style: 'classical'}}
a.relations; a.baseline.random_mean; a.baseline.verdict; a.text;
dn.proportions.generate({system: 'golden', width: 16180, height: 10000, view: 'front', at: [0, 0, 0], levels: 2});  // {graph, objects, text}
dn.proportions.example('gothic', {size: 30000, svg: true});
dn.proportions.example('classical');            // 古典立面的分析
```

节点：

- **比例分析**（`proportion.analyze`）：输入 Outline、Bays、Storeys、Openings、Parts（几何，读外包框）、Plane（默认前视）、Systems、Style、Tolerance（%）、Trials；输出 Report、Relations、Errors（%）、Lines（关系线）、Found、Random（随机平均）、Data（JSON）。
- **控制线**（`proportion.lines`）：System、Plane、Width、Height、Levels → Curves、Frame、Steps（步骤文本）。

## 例子

1. **古典立面**（49A 的 classical，48 × 12 米板楼的长立面）：见 `batch48_rule_geometry.md` 的“48B 做完”。
2. **哥特剖面**（方形法）：见上面第 5 节。
