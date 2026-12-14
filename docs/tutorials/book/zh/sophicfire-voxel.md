---
book: Sophicfire 教程
chapter: 21
title: 体素：一块一块地搭
kicker: 点一下放一块，一张像素图变成一个立体，一个形体装满方块
---

::lead
体素就是三维的像素：一个个同样大小的小方块，排在一个看不见的格子里，每块一个颜色。像素风的角色、积木式的模型、方块浮雕，用曲面来做很慢，一块一块地放方块最快。Sophicfire 的体素物体可以手工搭，也可以从一张图片、从别的物体生成；做完能挖空、填实，再转成实体或网格，和别的物体放在一起。
::

::learn 本章你会学到
- `VoxelEdit`：点一下放一块，右键删，拉框一次放一片
- `VoxelFromObjects`：把一个形体装满方块
- `VoxelFromImage`：一张像素图变成一个立体
- `VoxelHollow`、`VoxelFill`、`VoxelToMesh`：挖空、填实、转成实体
::

::hero voxel/hero.png
一个 16 × 16 像素的苹果图，变成一个厚 6 格的立体，颜色照着图片来。
::

## Voxel 页

::step {lang}/voxel_tab.png frame
Voxel 页上的按钮：

- ((1)) 编辑体素：放、删、涂色、拉框、移动；
- ((2)) 从图片生成；
- ((3)) 从物体生成；
- ((4)) 挖空、填实；
- ((5)) 转成实体或网格。
mark 42,82,26 1
mark 106,82,26 2
mark 170,82,26 3
mark 266,82,26 4
mark 362,82,26 5
::

::tip 这一章的显示
体素物体用浅灰的 Balloon 显示来拍，颜色看得清楚。体素物体一次画完，十万块也能顺畅地转视图；块和块之间的细缝只是显示用的，转成实体时没有缝。
::

## 手工搭

::hero voxel/edit.png
格子大小 6，在底板上点出一个 L 形，再在两头各叠一块。
::

::step voxel/edit.png
运行 `VoxelEdit`，什么都不选，直接回车，新建一个体素物体；视图里出现一块底板：

```
VoxelEdit CellSize=6 GridSize=12 Color=#d67848
```

- 在底板上点一下，放一块；点在一块的某个面上，就贴着这个面再放一块，所以能一层层往上叠；
- 右键单击删掉一块；按住 [[Shift]] 拖，沿着同一层连续放一排；
- [[Enter]] 结束；每一下都是一步撤销。

`CellSize` 是方块的边长，`GridSize` 是底板有多少格，`Color` 是当前颜色（也可以写调色板的编号）。
::

::step
`Mode=` 切换别的编辑方式：

- `Remove` 删除，`Paint` 给点到的块换成当前颜色；
- `Box` 从一块拖到另一块，一次放、删或涂一整片，`BoxHeight` 定厚度；
- `Move` 先选几块，再按格子拖动它们。

右边的体素面板替你打这些选项，命令行照样能用。
::

## 从物体生成，挖空，转成实体

::pair
voxel/from_objects.png | 一个球和一块板，装满边长 3 的方块
voxel/cubes.png | 挖空以后转成一个个方块的实体
::

::step voxel/from_objects.png
选中一个或几个封闭的物体（网格、SubD、曲面、多重曲面都行），把它们装满方块：

```
Sphere 0,0,22 22
Box -30,-30,0 30,30,0 6
VoxelFromObjects CellSize=3 DeleteInput=Yes Enter
```

里面、外面按物体的形状判断；颜色取物体的显示颜色。`CellSize` 不给时，取物体最长边除以 40。
::

::step voxel/cubes.png
`VoxelHollow` 删掉六面都被包住的块，只留一层外壳，方块数少很多；`VoxelFill` 反过来，把从外面进不去的空格都填上。

`VoxelToMesh` 把体素变成实体：

```
VoxelToMesh Style=Cubes Enter
```

`Style=Blocky`（默认）只留露在外面的面，同色、同平面的面合成大块，每种颜色一个封闭的多重曲面；`Cubes` 每块一个方块，适合 3D 打印前检查或做成积木。
::

## 一张图片变成立体

::pair
voxel/apple_icon.png | 一张 16 × 16 的像素图（放大显示）
voxel/from_image.png | VoxelFromImage 之后
::

::step voxel/from_image.png
`VoxelFromImage` 读一张 PNG 或 JPG：

```
VoxelFromImage Resolution=16 Thickness=6 Colors=5 CellSize=3 apple.png
```

再点一下（或回车）定位置：图片的底边中点放在这里。

- `Resolution` 是图片长边上取多少格；
- `Thickness` 是多厚（格数）；
- `Colors` 把图片的颜色归并成几种；
- `Shape=Round` 做成边缘薄、中间厚的枕头形，`Relief` 按亮度定厚度，`Flat` 等厚。

图片里白色的背景不会变成方块。
::

::tip 体素和别的功能
体素物体存进 3dm 时同时存一份方块网格，别的软件打开能看到它的形状。要圆润的形，把体素交给 `VoxelRemesh`（第 19 章）重建成均匀的网格再雕刻；要乐高式的砖块拼法，见第 23 章 Bricks。
::

::ai 让 AI 来做
`VoxelFromObjects`、`VoxelHollow`、`VoxelFill`、`VoxelToMesh` 都是选中物体再运行，AI 直接用。手工放块要在视图里点击：AI 可以用 `send_input click=[x,y,z]` 一下一下地点，但大批的块更适合先用别的命令做出形体，再 `VoxelFromObjects`。`get_object` 给出体素物体有多少块、几种颜色。
::

::recap 小结
- `VoxelEdit` 手工搭：点一下放一块，右键删，[[Shift]] 拖放一排，`Mode=Box` 拉一片。
- `VoxelFromObjects` 把形体装满方块，`VoxelFromImage` 把图片变成立体。
- `VoxelHollow` 挖空、`VoxelFill` 填实，`VoxelToMesh` 转成实体。
::

**练一练**：用 `VoxelEdit` 搭一个 3 × 3 × 3 的立方体（底板上点 9 下，再往上点两层），然后 `Mode=Paint` 把正面中间那块涂成另一种颜色，最后 `VoxelToMesh` 看看得到了几个实体（每种颜色一个）。
