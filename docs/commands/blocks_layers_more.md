# 图块属性、导出链接图块、图层书、嵌套剖面图、按面包上色（AddMissingBlockAttributeKeys、ConvertTextToBlockAttribute、ExportLinkedBlocks、LayerBook、NestedClippingDrawing、SetPerFaceColorByFacePack）

> 内部 ID：`edit.add_missing_block_attribute_keys`、`edit.convert_text_to_block_attribute`、`edit.export_linked_blocks`、`edit.layer_book`、`drafting.nested_clipping_drawing`、`display.set_per_face_color_by_face_pack`
> 命令：`AddMissingBlockAttributeKeys`、`ConvertTextToBlockAttribute`、`ExportLinkedBlocks`、`LayerBook`、`NestedClippingDrawing`、`SetPerFaceColorByFacePack`
> 入口：Edit 菜单（Blocks、Layers）；Drafting 菜单（Clipping Drawings）；Display 工具栏；命令行

## 流程

```text
ConvertTextToBlockAttribute   选文字（模型里，或 BlockEdit 里图块的文字）→ 每个文字问一次键名（回车用建议的）
                              → 文字变成字段 %<BlockAttributeText("键","提示","默认值")>%，默认值是原来的文字，显示不变
ExportLinkedBlocks            选链接图块的实例（回车：所有链接图块）→ 选项 Folder=原位置|<文件夹>
                              → 每个链接图块写成一个 .3dm（原位置：写回它链接的文件；文件夹：<图块名>.3dm）
LayerBook                     选项 Layers=TopLevel|All、View=Top|Front|Right|Perspective、Paper=A4|A3…、Landscape=Yes|No
                              → 一个有物体的图层一页（页名 “LayerBook <n> <图层>”），每页一个细节视图只显示这一层，页上写图层名
                              → 再运行：先删掉旧的图层书页，重新做
NestedClippingDrawing         先选出图的剖切面 → 再选限住它的剖切面（一个或几个，回车）→ 和 ClippingDrawings 一样的选项和放置
SetPerFaceColorByFacePack     选 SubD → 每个面按所在的面包上色（四边形排成的矩形网格一块一色；三角、五边等单独一块）
                              选项 Clear：去掉这些颜色
```

| 情况 | 行为 |
|---|---|
| 图块属性的值显示在哪 | 图块里的字段文字在每个实例里显示该实例的值；实例上没有这个键时显示默认值；模型里单独的字段文字显示默认值 |
| 链接图块 | 有链接文件路径的图块（只链接，或链接并嵌入）都算；写出的文件里有定义的物体、用到的图层和嵌套图块 |
| 图层书的页 | 所有页用同一个比例、同一个取景（整个模型），翻页时位置不跳；只有被选中的那一层在细节里显示 |
| 嵌套剖面图更新 | 记住限住它的剖切面（存进选项文字），UpdateClippingDrawings、EditClippingDrawings 照常；限住的剖切面被删了就不再限 |
| 面包 | 文件里读来的 SubD 已有面包（Rhino 打包过）就用它的；没有就自己分：从一个四边形开始往四个方向长成最大的矩形 |
| 撤销 | 每个命令一步（ExportLinkedBlocks 不改模型，没有撤销） |
