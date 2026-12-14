# 物理找形节点（Physics 类：目标 + 求解器，实时求解、拖动粒子）

> 入口：NodeEditor 节点库的“物理”类（`phys.*`，25 种）；没有新命令，注册表不变

## 流程

```text
MeshPlane（10×10 格）──► Mesh Springs ──Goals──────────────► Solver.Goals
                              └─Corners──► Anchor ──Goal────► Solver.Goals 2
MeshPlane ───────────────────────────────► Load ──Goal──────► Solver.Goals 3
                                                              Solver ──Geometry──► 预览 / Bake
```

- **目标（Goal）**：每个目标节点出一个（或一串）目标值。目标在连线上走，像几何一样，但不预览、不烘焙。
- **粒子**：目标里开始位置相同（容差内）的点是同一个粒子；所以 Mesh Springs 的弹簧、Anchor 的角点、Load 的网格顶点会接在一起。
- **Solver 求解器**：一次跑到静止（每次迭代最大移动小于 Threshold）或者跑满 Iterations。输出：
  - Geometry：每个目标“从哪个形状来”（Mesh Springs 的网格、Length 的线、Rod 的多段线、Show 交进来的形状……）就把那个形状按粒子的新位置还回来；同一个网格的几百根弹簧只还一个网格
  - Iterations、Energy（各目标还想移动的量的加权平方和，静止且全部满足时是 0；载荷不计）
  - 粒子本身和目标的线不单独输出（几百个点和线会被预览、Bake 出来）；要点就把点交给 Show，从 Geometry 拿回来
- **Live Solver 实时求解器**：同样的输入输出，多一个 Play、Bouncy、Steps。Play 开着时每一帧（约 1/60 秒）走 Steps 次迭代，视口里看着它动；静止了就不再算，改了上游（比如载荷）就从现在的位置接着动。右侧面板有 **播放 / 暂停** 和 **重置** 按钮，下面一行“粒子数、迭代数、能量、在动 / 静止 / 暂停”。
- **抓（Grab）**：Live Solver 播放时，在视口里用左键按住它的一个粒子（8 像素内）拖：粒子被一只“手”拉着，沿着正对视线的平面走；松开就放开，让它自己回到平衡。别处的点击照常是视口自己的操作。
- **Bake**：Solver / Live Solver 的 Geometry 像别的节点一样 Bake 成物体。

### 节点（25 种）

| 节点 | 输入 → 输出 | 做什么 |
|---|---|---|
| Anchor 锚点 | Point、Target（可空）、Strength（10000）、Hard → Goal | 把点留在原处（或拉到 Target） |
| Anchor XYZ 坐标锚点 | Point、X、Y、Z（开关）、Strength、Hard → Goal | 只锁勾上的坐标，其他方向能滑 |
| Load 载荷 | Points（点、网格、曲线）、Force（0,0,-0.01）、Strength → Goal | 给点一个力；向下是悬挂网，向上是拱壳 |
| Ground 地面 | Points、Plane、Strength、Hard → Goal | 点不能到平面背面 |
| Length 长度 | Line、Rest（0：现在的长度）、Min、Max、Strength → Goal | 弹簧；Max 大于 Min 时只在区间外起作用（夹住长度） |
| Equal Length 等长 | Lines（整列）、Strength → Goal | 所有线都想要它们的平均长度 |
| Angle 角度 | Line A、Line B、Angle（度，可空：现在的角）、Strength → Goal | 两条线想成这个角 |
| Rod 杆 | Polyline、Strength → Goals | 抗弯：每相邻三点想成一直线（闭合的也绕过接缝） |
| Hinge 铰 | A、B、C、D、Angle（度，可空；0 是平的）、Strength → Goal | 共边 A-B、尖 C、D 的两个三角形之间的折角 |
| Planarize 平面化 | Mesh、Strength → Goals | 每个四边形面想变平 |
| Smooth 光顺 | Mesh、Strength → Goals | 每个内部顶点想在它邻点的中间 |
| Soap Film 肥皂膜 | Mesh、Strength → Goals | 最小曲面：内部顶点去余切权重的邻点中心（边要锚住） |
| Pressure 压力 | Mesh、Pressure（0.1）、Strength → Goals | 每个面沿法向推，力 = 面积 × 压力（闭合网格会鼓起来） |
| Volume 体积 | Mesh、Volume（可空：现在的体积）、Strength → Goal | 闭合网格想要这个体积 |
| Co-planar 共面 | Points（整列）、Strength → Goal | 点想在一个平面上 |
| Co-linear 共线 | Points（整列）、Strength → Goal | 点想在一条直线上 |
| Co-circular 共圆 | Points（整列）、Strength → Goal | 点想在一个圆上 |
| On Curve 在曲线上 | Point、Curve、Strength、Hard → Goal | 点想在曲线上（能沿着滑） |
| On Plane 在平面上 | Point、Plane、Strength、Hard → Goal | 点想在平面上 |
| On Mesh 在网格上 | Point、Mesh、Strength、Hard → Goal | 点想在网格上 |
| Sphere Collide 球碰撞 | Points（整列）、Radius（0.5）、Strength → Goal | 点周围半径的球互相推开 |
| Mesh Springs 网格弹簧 | Mesh、Factor（1）、Strength → Goals、Lines、Naked、Corners | 每条边一个 Length（静长 = 边长 × Factor）；外露顶点、角点（外露且只有两条边） |
| Show 显示 | Geometry → Goal | 把形状原样交给求解器，从 Geometry 里出来时点已经跟着粒子动了 |
| Solver 求解器 | Goals、Goals 2–4（可空）、Iterations（2000）、Threshold（1e-7）、Momentum（0.9）、Tolerance（0：模型容差）→ Geometry、Iterations、Energy | 跑到静止 |
| Live Solver 实时求解器 | Goals、Goals 2–4、Play、Bouncy、Steps（10）、Threshold、Tolerance → 同上 | 每帧走几步，看着它动 |

一个输入只能接一条线，所以求解器有四个 Goals 输入；更多的目标用树类的 Merge 合在一起再接。
