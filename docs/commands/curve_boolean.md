# CurveBoolean（曲线布尔，点选区域取轮廓）

> 内部 ID：`curve.curve_boolean`、`curve.curve_boolean_deleteinputs`
> 入口：Curve Tools 标签和左侧栏 Curve Tools 里的 Curve Boolean 按钮（左键、右键）；Curve 菜单 Curve Edit Tools 下；命令行

## 流程

```text
CurveBoolean
  选择曲线（可先选），回车
  在要保留的区域里点（可以点多个；再点一次取消）
    选项：DeleteInput=No / Yes、CombineRegions=Yes / No、Output=Curves / Regions
    → 选中的区域高亮（半透明填色），轮廓粗线
  回车：生成轮廓曲线
```

| 情况 | 行为 |
|---|---|
| 区域 | 所有选中的曲线在交点处切开，围成的每一块最小的封闭区域都可以点选；点在哪一块里，就选哪一块 |
| 一个区域的轮廓 | 闭合的曲线（一条多重曲线）；区域里有洞（被围在里面的封闭曲线），洞的边界也作为一条闭合曲线输出 |
| CombineRegions=Yes（默认） | 相邻的选中区域合成一块，只要外轮廓（和洞）；No：每块各自一条轮廓，相邻的边各出一份 |
| 曲线必须在一个平面上 | 所有选中的曲线要共面（公差内）；不共面时提示，不做 |
| 开放的曲线 | 可以参与：它只要和别的曲线一起围成封闭区域就行（例如一条直线把圆切成两半） |
| 点在没被围住的地方 | 提示“这里不是封闭区域”，不选 |
| DeleteInput | No（默认）：原曲线保留；Yes：删掉用到的原曲线。右键按钮 = DeleteInput=Yes |
| 结果 | 放在当前图层；结束时选中新曲线；一步撤销 |
| Esc | 不生成 |
