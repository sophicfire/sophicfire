# ShowEnds、CheckNewObjects、InvertandHide、ClearAnalysisMeshes（分析栏里剩下的几个小工具）

> 内部 ID：`analyze.show_ends`、`analyze.check_new_objects`、`analyze.invertand_hide`、`analyze.clear_analysis_meshes`
> 入口：布局原有的位置（WhereIs 可以看到；CheckNewObjects 是 Check 按钮的右键）；命令行

## 流程

### ShowEnds

```text
ShowEnds
  选曲线（可以先选），回车
  → 每条开放曲线的两个端点画成醒目的点；
    和别的曲线端点离得近但没对上（距离在公差到 10 倍单位之间）的端点画成红点，并画一条红线连到它最近的那个端点
    命令行：“12 curve ends; 2 pairs nearly meet but do not (0.03 and 0.2 apart).”
  选项：Zoom（缩放到下一对没对上的端点）
  回车或 Esc 结束
```

### CheckNewObjects

```text
CheckNewObjects
  → 打开：命令行 “New objects will be checked.”；再运行一次就关掉
  打开时：每个命令做出新物体（或改了物体）以后，自动对这些物体做一次 Check；
    有问题时命令行说 “Check: 1 new object is not valid — …”（和 Check 同一句话），没问题时不说话
```

### InvertandHide

```text
InvertandHide
  → 没选中的东西全部隐藏（选中的留着、仍然选中）；Show 全部回来
  什么都没选时：说 “Nothing selected: nothing hidden.”
```

### ClearAnalysisMeshes

```text
ClearAnalysisMeshes
  → 清掉曲率图、拔模角、厚度、斑马纹用的细网格缓存；还开着的彩色图下次画的时候自动重做
  命令行：“Analysis meshes cleared (about 34 MB).”
```

| 情况 | 行为 |
|---|---|
| ShowEnds 的“快对上了” | 端点距离大于文档公差、但小于 10 倍单位长度（文档单位下的 10）时才算“快对上了”；更远的算本来就不打算接 |
| ShowEnds 封闭曲线 | 没有端点，跳过 |
| CheckNewObjects 的范围 | 只查曲面、多重曲面、网格、曲线；状态记在程序里（不存文件），重开程序是关的 |
| 撤销 | ShowEnds、ClearAnalysisMeshes 不改物体；InvertandHide 和 Hide 一样（隐藏本身不进撤销记录，跟 Hide 现在的做法一致） |
