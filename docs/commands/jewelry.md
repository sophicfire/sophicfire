# 首饰工具（戒指、宝石、镶口、密钉、金属重量）

> 内部 ID：`jewelry.ring_size`、`jewelry.ring_shank`、`jewelry.gem`、`jewelry.gem_on_surface`、`jewelry.gems_on_curve`、`jewelry.pave`、`jewelry.prongs`、`jewelry.bezel`、`jewelry.cutter`、`jewelry.gem_report`、`jewelry.metal_weight`
> 命令：`RingSize`、`RingShank`、`Gem`、`GemOnSurface`、`GemsOnCurve`、`Pave`、`Prongs`、`Bezel`、`GemCutter`、`GemReport`、`MetalWeight`
> 入口：新的 “Jewelry” 菜单和工具栏标签；命令行

## 流程

```text
RingSize      选手寸标准 US|EU|UK|JP|HK|CN（或直接输入内径 mm）→ 一个圆（内圈），名字写着手寸
RingShank     选内圈（或 RingSize 一步做）→ 截面：选一条曲线，或用预设（D 形、平、圆、刀边、方）→
                Width=3、Thickness=1.8（底部），顶部可另设 TopWidth / TopThickness（上宽下窄）
              → 一个封闭的多重曲面戒臂（History：改截面或手寸，戒臂跟着变）
Gem           Cut=Round|Princess|Oval|Pear|Marquise|Emerald|Cushion|Heart|Baguette|Trillion|Asscher|Radiant →
                Size=直径或长×宽（mm）、比例用各切工的标准值（冠高、亭深、腰厚，可改）
              → 一颗宝石（封闭多重曲面，刻面是平面），记得切工和尺寸（Properties 里能看能改）
GemOnSurface  选宝石（或设好切工、尺寸）→ 点在曲面 / 多重曲面 / SubD 上 → 宝石贴着表面法线放好（腰在表面上，可调 Depth）；
                可连续点；拖动时沿表面滑动
GemsOnCurve   选曲线（通常在戒臂上）→ 宝石沿线排：Gap=0.2（宝石之间）、SizeFrom / SizeTo（渐变大小）、
                Count=Auto（按长度排满）或数值，贴着曲线下面的表面法线
Pave          选一片面（或画一个范围）→ 密钉：MinSize / MaxSize、Gap=0.2、按面的形状自动排紧（六角密排，再松弛）
Prongs        选宝石 → 爪：Count=4|6|自定、Height、Diameter=0.7、Shape=Round|Claw|V、
                Pave 模式下相邻宝石共用爪（Shared=Yes）
Bezel         选宝石 → 包镶：Height、Thickness、Lip（压边）
GemCutter     选宝石 → 开孔的刀具体（台阶孔 + 通孔，Clearance=0.05）→ 可直接对戒臂 BooleanDifference
GemReport     选宝石 → 一张表：每种切工、尺寸的颗数、估算克拉（按密度：钻石 3.52，可改）；可存 CSV
MetalWeight   选封闭的实体 → 体积 × 密度：预设 18K 黄金、18K 白金、14K、铂金 950、925 银等 → 克数
```

| 情况 | 行为 |
|---|---|
| 改宝石尺寸 | Properties 改尺寸，宝石原位重建；爪、刀具（如果是 History 生成的）跟着变 |
| 单位 | 首饰按毫米；文件不是毫米时提示（不自动改单位） |
| 撤销 | 每个命令一步；连续放宝石每颗一步 |
