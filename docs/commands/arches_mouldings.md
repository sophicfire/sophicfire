# 拱、涡卷和线脚库（48A）

> 内部 ID：`curve.arch`、`curve.volute`、`curve.moulding`
> 命令：`Arch`、`Volute`、`Moulding`

## 命令

```
Arch Type=ogee Span=100 Rise=80 0,0          # 左拱脚点；Enter 用工作平面原点
Arch Type=tudor Span=120 Depth=12 0,0        # 带拱圈：一条闭合曲线
Arch Type=All Span=100 0,0                   # 九种并排（对照图）
Arch Types                                   # 列出类型
Volute Turns=3 Ratio=0.65 Radius=80 Eye=10 Hand=Right 0,0
Moulding Profile=cornice Module=10 0,0       # 截面
Moulding Profile=base Module=8 Path=Pick     # 再点要扫的曲线
Moulding Stack=fillet:0.2,ovolo:0.6:0.1 Module=5 Path=17 Side=Left
Moulding Profiles                            # 列出截面
```

每个选项都写成 `名=值`，MCP 的 `run_command` 一行就能给全。选项记住到下次（换 `Type=` 时矢高、Ratio、Lower 回到那一型的默认；`Depth` 和 `Path` 每次从无开始）。图按类型命名：`Ogee1`、`Volute1`、`Cornice1`……一次运行一个撤销步。拱、涡卷、无路径的截面都画在工作平面里（顶视图里就是平放的作图）。

## 脚本

```js
dn.tracery.arch('Door', {type: 'ogee', span: 100, rise: 80, depth: 0, at: [0, 0], angle: 0});
dn.tracery.root('Door', 'h', 90);                 // 改矢高
dn.tracery.volute('Scroll', {turns: 3, ratio: 0.65, radius: 80, eye: 10, hand: 'right', at: [300, 0]});
dn.tracery.moulding('Crown', {profile: 'cornice', module: 10, at: [0, -200]});
dn.tracery.moulding('Edge', {stack: 'fillet:0.2,torus:0.6', module: 1});
dn.tracery.get('Door');                           // 每一步的状态和值
dn.tracery.handles('Door', 'upper_w');            // rise:Top、point:B ...
```

扫掠在脚本里用 `dn.command('Moulding Profile=cornice Module=10 Path=' + id)` 或 `dn.sweep1`。
