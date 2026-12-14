// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B: KNOWN_FAILING. Tasks that fail today, each with why, for the kernel cards that come later (39C-style).
// The ladder is never made to pass by changing kernel code in the card that adds a task: a task that fails goes here.
// When a later card fixes one, the runner reports it "fixed" and it is taken off this list.
#include "kernel_ladder/Ladder.h"

namespace ladder {

const std::vector<std::pair<std::string, std::string>>& knownFailing()
{
    static const std::vector<std::pair<std::string, std::string>> k = {
        // 02 Booleans (found 2026-11-28, card 60B)
        {"02_union_edge_touch", "两个立方体只碰一条边：并集合不成封闭实体，什么也没给（应给两个分开的实体）"},
        {"02_tangent_difference", "盒子减去内切圆柱（四条切线，上下两端又共面）：合不成封闭实体；提示说是共面面，没有退回 OCCT"},
        {"02_knife_edges", "盒子减去与底面相切的横圆柱：两块各带刀口边，合不成封闭实体"},
        {"02_steinmetz", "两根 r 5 圆柱十字相交求交集：合不成封闭实体（交线过两圆柱的切点）"},
        // 05 fillets
        // 06 chamfers
        {"06_cylinder_top_rim", "圆柱顶边倒角 1：面积少 0.053、体积少 0.075、质心偏离轴 1e-4，OCCT 量的一样，是倒角面本身不是正圆锥"},
        // 07 shell and offset
        {"07_shell_free_loft", "04 层自由放样抽壳 0.5 开顶：说厚度超过曲面弯曲半径，可 maxShellThickness 给的上限是 1.83，两处判断不一致"},
        {"07_thicken_hemisphere", "半球的曲面（布尔裁剪过的旋转面）复制出来交给 OCCT 加厚：转换后 OCCT 检查说形体是坏的"},
        // 09 curved architecture
        {"09_shell_roof_four", "四支点薄壳 0.2 厚：做出了实体，但转成 OCCT 后检查说是坏的，无法交叉核对"},
        {"09_shell_roof_three_thick", "三支点薄壳 0.12 厚：同上，转成 OCCT 后是坏的（批 59B 记过三支点角部太尖、加厚失败）"},
    };
    return k;
}

}  // namespace ladder
