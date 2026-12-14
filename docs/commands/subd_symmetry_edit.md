# SubD 对称编辑（X / Y / Z 实时对称、物体镜像、镜像复制）

> 内部 ID：`transform.symmetry`、`subd.sub_dmirror_copy`

## 流程

```text
Symmetry           选项 Axis=Off|X|Y|Z，Frame=World|Local（World：过世界原点的平面；Local：物体自己的中心和方向）
                    状态栏一个按钮显示当前对称（如 “对称 X”），点它循环切换
（开着时）          选中部件 → 按位置在对面找对应的点（容差按物体大小）、边、面，加进本次操作；
                    Gumball 移动 / 旋转 / 缩放时对面按镜像跟着；E、C、L、P、Delete、Bridge、SubDRelax 都包含对面
                    对面找不到时命令行说明有几处没找到
SubDMirrorCopy     选物体，选项 Axis=X|Y|Z、Frame → 复制一份镜像的（名字加 “_mirror”），选中
（物体镜像）        已有的 Mirror 对 SubD 照常用
```

| 情况 | 行为 |
|---|---|
| 镜面上的点 | 只在镜面内移动（不会跑到另一侧） |
| 两边不完全对称 | 找最近的对应点；找不到的只改这一侧并提示 |
| 撤销 | 和原操作同一步 |
