// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N item 9): the pattern library. See PatternLibrary.h. Here:
// the library's table (names and rules), the repeated cells (each built by its rule from points, segments and arcs in
// cell units, where one repeat across is 1), the tiling of a cell over its lattice, the seventeen wallpaper groups, and
// turning the centre lines into curves and tiles. The patterns made straight over the rectangle are in
// PatternLibraryGrow.cpp. Our own construction of public geometric rules; no product's drawings copied.
#include "core/PatternLibrary.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <functional>

#include "core/PatternLibraryParts.h"

namespace dn::patterns {

namespace parts {

double len(Vec2 a) { return std::hypot(a.x, a.y); }
Vec2 unit(Vec2 a)
{
    const double l = len(a);
    return l > 0 ? Vec2{a.x / l, a.y / l} : Vec2{1, 0};
}
Vec2 polar(double r, double a) { return {r * std::cos(a), r * std::sin(a)}; }

void polyline(std::vector<ProductCurve>& out, const std::vector<Vec2>& pts, bool closed)
{
    for (size_t i = 0; i + 1 < pts.size(); ++i) out.push_back(segment(pts[i], pts[i + 1]));
    if (closed && pts.size() > 2) out.push_back(segment(pts.back(), pts.front()));
}

std::vector<ProductCurve> placed(const std::vector<ProductCurve>& curves, double k, Vec2 at)
{
    tracery::Affine2 t;
    t.a = k, t.d = k, t.tx = at.x, t.ty = at.y;
    std::vector<ProductCurve> out;
    out.reserve(curves.size());
    for (const auto& c : curves) out.push_back(tracery::transformCurve(c, t));
    return out;
}

}  // namespace parts

using namespace parts;

namespace {

constexpr double kPi = ON_PI;
const double kRoot3 = std::sqrt(3.0);

std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ---------------------------------------------------------------- the table

std::vector<PatternInfo> makeLibrary()
{
    std::vector<PatternInfo> v;
    auto add = [&](const char* id, const char* name, const char* zh, const char* fam, bool band, bool seeded, const char* rule, const char* ruleZh) {
        v.push_back({id, name, zh, fam, rule, ruleZh, band, seeded});
    };
    // bands: frets, scrolls, waves
    add("key", "Key fret", "回纹", "band", true, false,
        "1 Divide the band's height into five. 2 Draw the base and top lines. 3 From the base at 4/5 of the repeat go up 4, left 4, down 3, right 3, up 2, left 2, down 1, right 1: a square spiral standing on the base. 4 Repeat it, one unit apart.",
        "1 带高分五份。2 画上下边线。3 从底线 4/5 处起：上 4、左 4、下 3、右 3、上 2、左 2、下 1、右 1，成一个立在底线上的方螺旋。4 每隔一个单位重复。");
    add("key_alternating", "Alternating key", "交错回纹", "band", true, false,
        "1 The key fret's square spiral stands on the base line. 2 Turn a copy half round about the band's middle and move it half a repeat along: it hangs from the top line. 3 Repeat both.",
        "1 回纹的方螺旋立在底线上。2 复制一个绕带中心转半圈、再错开半个单位，挂在顶线上。3 两个一起重复。");
    add("round_key", "Round key", "圆回纹", "band", true, false,
        "1 A circle stands on the base line, touching it. 2 From the touching point draw half the circle, then half a circle on a centre moved in by one step, and so on: a spiral of half circles on two centres. 3 Repeat along the base. Shape: more or fewer turns.",
        "1 一个圆立在底线上、和底线相切。2 从切点画半圆，再以内移一步的圆心画半圆，如此交替：两个圆心的半圆螺旋。3 沿底线重复。形状值：圈数多少。");
    add("cloud_scroll", "Cloud scroll", "云纹", "band", true, false,
        "1 Two equal circles, one a little higher. 2 Draw their crossing (inner) tangent. 3 From each touching point wind a spiral of half circles inward, the two turning opposite ways: an S. 4 Repeat.",
        "1 两个等大的圆，一高一低。2 作它们的内公切线。3 从两个切点各向里卷半圆螺旋，转向相反，成 S 形。4 重复。");
    add("running_scroll", "Running scroll", "卷浪纹", "band", true, false,
        "1 Equal circles in a row. 2 Join each to the next by their crossing tangent, low on one, high on the next. 3 Each circle: the arc from where the line comes in round to where the next one leaves, and from there a spiral of half circles curling in. A wave breaking again and again.",
        "1 一排等大的圆。2 每两个相邻圆作内公切线，从前一个的下方连到后一个的上方。3 每个圆：从进来的切点沿圆走到出去的切点，再从那里向里卷半圆螺旋。像一浪接一浪。");
    add("square_wave", "Crenellation", "城垛纹", "band", true, false,
        "1 Base and top lines. 2 A line along the band steps up half the height and down again every half repeat: a square wave.",
        "1 上下边线。2 一条线每半个单位升高半带、再降下：方波。");
    add("zigzag", "Chevron", "折线纹", "band", true, false,
        "1 Points alternately low and high every half repeat, joined: a zigzag. 2 A second zigzag the same, moved up a third of the height.",
        "1 每半个单位一低一高取点连线成折线。2 再画一条一样的，向上移三分之一带高。");
    add("wave_lines", "Wave lines", "水波纹", "band", true, false,
        "1 Half circles a quarter repeat across, alternately above and below a line, end to end: a wave of arcs. 2 More rows, each one step up.",
        "1 直径半个单位的半圆，一上一下首尾相接成波。2 一行一行向上排。");
    add("chain_rings", "Linked rings", "连环纹", "band", true, false,
        "1 Circles in a row, each centre one repeat from the last. 2 The radius 0.6 of the repeat, so each ring passes through its neighbour.",
        "1 一排圆，圆心相距一个单位。2 半径是单位的 0.6，相邻两环互相穿过。");
    add("wave_scales", "Wave fans", "海水纹", "band", false, false,
        "1 Circles in rows, two radii apart, each row half a radius up and one radius along. 2 In each circle three to five rings, the upper half only. 3 Each row hides the rows behind it: keep only what no lower circle covers.",
        "1 圆排成行，圆心相距两个半径，每行升半个半径、错开一个半径。2 每个圆里画 3 到 5 圈同心圆，只取上半。3 下面一行挡住后面的：只留没被下面的圆盖住的部分。");
    add("scales", "Fish scales", "鱼鳞纹", "band", false, false,
        "1 Half circles opening upward in rows, one repeat across. 2 Each row half a repeat up and half along: the bottom of each scale touches where the two below meet.",
        "1 开口向上的半圆排成行。2 每行升半个单位、错开半个：每片鳞的底正好落在下面两片相接的地方。");
    add("lamellar", "Armour plates", "铠甲纹", "band", false, false,
        "1 Plates with straight sides and a round bottom, one repeat wide. 2 Rows half a plate along, each row lower than the one before and behind it: the upper row covers the lower one's top.",
        "1 直边圆底的甲片，一个单位宽。2 每行错开半片，上一行压住下一行的上部。");
    add("fans", "Ginkgo fans", "杏叶纹", "band", false, false,
        "1 A fan: an arc of a quarter circle with its two radii and two ribs between. 2 Rows half a fan along, the lower rows in front.",
        "1 扇形：四分之一圆弧加两条半径和两条筋。2 一行行错开半扇，下面的在前面。");
    // grids
    add("squares", "Square grid", "方格", "grid", false, false, "1 Lines across and up, one repeat apart.", "1 横竖线各隔一个单位。");
    add("brick", "Running bond", "砖缝", "grid", false, false,
        "1 Courses half a repeat high. 2 Joints across each course one repeat apart, each course's joints half a repeat along from the last.",
        "1 每皮砖高半个单位。2 竖缝每隔一个单位，上下两皮错开半个单位。");
    add("basket", "Basket weave", "编篮纹", "grid", false, false,
        "1 Squares half a repeat across. 2 Each holds three strips, across in one square and up in the next, like a checkerboard.",
        "1 边长半个单位的方块。2 每块里三条，横竖像棋盘一样交替。");
    add("herringbone", "Herringbone", "人字纹", "grid", false, false,
        "1 Bricks twice as long as wide. 2 One lies, the next stands at its end; the pair steps along the diagonal. 3 The whole turned an eighth round so the zigzag runs along.",
        "1 长是宽两倍的砖。2 一块横、一块竖在它的端头，沿对角线一步步排。3 整体转 45 度，人字顺着带走。");
    add("lozenge", "Lozenges", "菱格", "grid", false, false,
        "1 Two families of parallel lines, one leaning each way, half a repeat apart along: diamonds one repeat across, one and a half high.",
        "1 两组斜向的平行线，左右各一组：宽一个单位、高一个半单位的菱形。");
    add("triangles", "Triangles", "三角格", "grid", false, false,
        "1 Three families of lines at sixty degrees through the points of a triangular lattice: equal-sided triangles.",
        "1 三组互成 60 度的线过三角点阵的每个点：正三角形。");
    add("honeycomb", "Honeycomb", "蜂巢", "grid", false, false,
        "1 Points of a triangular lattice, one repeat apart. 2 Round each, a hexagon whose sides are halfway to the neighbours: regular hexagons sharing sides.",
        "1 三角点阵，点距一个单位。2 每个点周围作六边形，边在到邻点的一半处：共边的正六边形。");
    add("diagrid", "Diagrid", "结构线", "grid", false, false,
        "1 Diagonal lines both ways: diamonds one repeat across. 2 A level line through every second row of crossings, as rings tie a diagrid.",
        "1 两向斜线成菱形，宽一个单位。2 每隔一排交点加一条水平线，像斜交网格的环梁。");
    add("window_lattice", "Lantern lattice", "灯笼锦", "grid", false, false,
        "1 Squares half a repeat across. 2 In each a small frame in the middle, tied to the square's sides by four short bars. 3 Neighbouring frames lie across and upright in turn.",
        "1 边长半个单位的方格。2 每格中间一个小框，四根短棂连到格边。3 相邻的小框一横一竖交替。");
    // circles and stars
    add("linked_circles", "Linked circles", "七宝连钱", "star", false, false,
        "1 A square lattice, one repeat apart, and the middles of its squares. 2 A circle of half a repeat round every one: neighbours cross in lens shapes, four lenses round each little star.",
        "1 方点阵（点距一个单位）和每格的中心。2 每个点作半径半个单位的圆：相邻的圆交成梭形，四个梭形围着一个小四角星。");
    add("six_petal", "Six petals", "六瓣花", "star", false, false,
        "1 A triangular lattice, one repeat apart. 2 A circle of one repeat round every point: each circle passes through six neighbours and six petals open inside it.",
        "1 三角点阵，点距一个单位。2 每点作半径一个单位的圆：每个圆过六个邻点，里面开六瓣。");
    add("quatrefoil", "Quatrefoil", "四叶纹", "star", false, false,
        "1 A square grid; in each square a circle of radius R. 2 Four foils inside it touching each other and the circle: r = R sin(pi/4) / (1 + sin(pi/4)). 3 Each foil only its outer arc, from touching point to touching point.",
        "1 方格，每格内一个半径 R 的圆。2 圆内四个互相相切、又和外圆相切的叶：r = R sin(π/4) / (1 + sin(π/4))。3 每片叶只取外侧的弧，从切点到切点。");
    add("trefoil", "Trefoil", "三叶花", "star", false, false,
        "1 A triangular lattice; round each point a circle of radius R. 2 Three foils inside, touching each other and the circle: r = R sin(pi/3) / (1 + sin(pi/3)), each only its outer arc.",
        "1 三角点阵，每点一个半径 R 的圆。2 圆内三片互切、又切外圆的叶：r = R sin(π/3) / (1 + sin(π/3))，每片只取外弧。");
    add("star8", "Eight-point stars", "八角星", "star", false, false,
        "1 A square lattice. 2 Round each point two squares, one turned an eighth round: their outline is an eight-point star with its tips half a repeat out. 3 The tips meet the neighbours' tips; crosses open between.",
        "1 方点阵。2 每点两个正方形，一个转 45 度：外轮廓是八角星，尖离中心半个单位。3 星尖和邻星的尖相碰，中间留出十字。");
    add("star6", "Six-point stars", "六角星", "star", false, false,
        "1 A triangular lattice. 2 Round each point two triangles, one turned half round: a six-point star, tips half a repeat out. 3 Tips meet; small triangles and hexagons open between.",
        "1 三角点阵。2 每点两个正三角形，一个倒过来：六角星，尖离中心半个单位。3 星尖相碰，中间留出小三角和六边形。");
    add("sunflower", "Sunflower", "葵花籽纹", "star", false, false,
        "1 From the middle, point k at radius c times the square root of k and turned 137.5 degrees (the golden angle) from the last. 2 A small circle round each point: seeds in crossing spirals.",
        "1 从中心起第 k 个点：半径 c·√k，比上一个转 137.5 度（黄金角）。2 每点一个小圆：交叉螺线排列的籽。");
    // Archimedean and 2-uniform tilings
    add("kagome", "Trihexagonal 3.6.3.6", "三六边形 3.6.3.6", "uniform", false, false,
        "1 Three families of parallel lines at sixty degrees, the same distance apart. 2 Move one family half that distance, so no three lines meet: triangles and hexagons, two of each at every corner.",
        "1 三组互成 60 度、间距相同的平行线。2 把其中一组平移半个间距，三条线不再交于一点：每个角两个三角、两个六边形。");
    add("octagon_square", "Truncated square 4.8.8", "八方 4.8.8", "uniform", false, false,
        "1 A square grid. 2 In each square a regular octagon touching its sides: side a, the square a(1 + sqrt 2). 3 Small squares stand where four octagons meet.",
        "1 方格。2 每格一个贴着四边的正八边形：边长 a，方格边长 a(1 + √2)。3 四个八边形之间是小正方形。");
    add("truncated_hex", "Truncated hexagonal 3.12.12", "十二边形 3.12.12", "uniform", false, false,
        "1 A triangular lattice. 2 Round each point a regular twelve-sided figure reaching halfway to the neighbours: sides shared six ways, small triangles between.",
        "1 三角点阵。2 每点一个正十二边形，边心到邻点的一半：六面共边，之间是小三角。");
    add("rhombitrihex", "Rhombitrihexagonal 3.4.6.4", "菱三六 3.4.6.4", "uniform", false, false,
        "1 A triangular lattice one repeat apart. 2 Round each point a hexagon of side a = 1 / (1 + sqrt 3). 3 Join facing corners of neighbouring hexagons: squares between them, triangles where three meet.",
        "1 三角点阵，点距一个单位。2 每点一个边长 a = 1 / (1 + √3) 的六边形。3 连相邻六边形相对的角：之间是正方形，三个相遇处是三角形。");
    add("snub_square", "Snub square 3.3.4.3.4", "扭棱方 3.3.4.3.4", "uniform", false, false,
        "1 A square lattice. 2 A square on each point turned 15 degrees, another on each square's middle turned 15 degrees the other way, sharing corners. 3 Join every two corners one side apart: triangles fill the rest.",
        "1 方点阵。2 每点一个转 15 度的正方形，每格中心一个反转 15 度的，角相接。3 把相距一个边长的角都连起来：其余是三角形。");
    add("elongated_tri", "Elongated triangular 3.3.3.4.4", "长三角 3.3.3.4.4", "uniform", false, false,
        "1 Rows of squares and rows of triangles in turn, all sides one length. 2 Each triangle row moves the next square row half a side along.",
        "1 一行正方形、一行三角形交替，边长都一样。2 每过一行三角，下一行方块错开半个边长。");
    add("uniform2_tts", "2-uniform [3^6; 3^3.4^2]", "2-均匀 [3^6; 3^3.4^2]", "uniform", false, false,
        "1 As the elongated triangular tiling, but two rows of triangles to every row of squares: two kinds of corner (six triangles; three triangles and two squares).",
        "1 和长三角一样，但每行方块配两行三角：两种角（六个三角；三个三角加两个方块）。");
    add("uniform2_tss", "2-uniform [3^3.4^2; 4^4]", "2-均匀 [3^3.4^2; 4^4]", "uniform", false, false,
        "1 One row of triangles to every two rows of squares: corners of four squares, and of three triangles and two squares.",
        "1 每行三角配两行方块：四个方块的角，和三个三角加两个方块的角。");
    // pentagons
    add("cairo", "Cairo pentagons", "开罗五边形", "pentagon", false, false,
        "1 A square grid, its squares coloured like a checkerboard. 2 In each a short bar through the middle, across in one colour and upright in the other, 0.549 of the side long. 3 Join each bar end to the two nearest corners; the grid lines go: equal-sided pentagons, four round each corner.",
        "1 方格，按棋盘分两色。2 每格中间一根短杆，一色横、一色竖，长 0.549 倍边长。3 每个杆端连到最近的两个角，去掉方格线：等边五边形，每个格点四个。");
    add("pentagon_house", "House pentagons", "屋形五边形", "pentagon", false, false,
        "1 A row of houses: square walls half a repeat high, a roof rising half a repeat to the middle. 2 Above, the same houses upside down, their points in the valleys between the roofs. 3 Repeat the pair of rows.",
        "1 一行“房子”：墙高半个单位，屋顶在中间升高半个单位。2 上面一行倒过来的房子，尖插在下面屋顶之间。3 两行一组重复。");
    add("pentagon_split", "Split hexagons", "分六边五边形", "pentagon", false, false,
        "1 A honeycomb. 2 Cut each hexagon across, from the middle of one side to the middle of the opposite one: two pentagons.",
        "1 蜂巢格。2 每个六边形从一边中点到对边中点切开：两个五边形。");
    add("penrose", "Penrose rhombs", "彭罗斯菱形", "aperiodic", false, false,
        "1 Ten thin triangles round a point (a wheel). 2 Cut each by the golden ratio: a wide triangle into a wide and a thin one, a thin one into two thin and a wide; keep the bigger pieces' directions. 3 Repeat until the sides are a repeat long. 4 Draw two sides of each triangle: pairs join into thick and thin rhombs that never repeat.",
        "1 一个点周围十个窄三角形（轮）。2 按黄金比切：宽三角切成一宽一窄，窄三角切成两窄一宽。3 反复切到边长是一个单位。4 每个三角只画两条边：两两合成胖瘦两种菱形，永不重复。");
    // deformed tiles
    add("escher_shift", "Shifted tile", "平移变形块", "deformed", false, false,
        "1 A square tile. 2 Replace its bottom side by an S of two arcs (up, then down), and its left side by another S. 3 The top side is the bottom moved up, the right side the left moved across: the tiles still fit, every one the same.",
        "1 方块。2 底边换成两段弧的 S 形（先上后下），左边换成另一个 S。3 顶边是底边平移上去，右边是左边平移过去：块还是拼得严，每块一样。");
    add("escher_turn", "Turned tile", "旋转变形块", "deformed", false, false,
        "1 A square tile with one corner on a turning point. 2 Bend its bottom side into an arc; the left side is that arc turned a quarter round about the corner. 3 Bend the top side the other way; the right side is it turned about the opposite corner. 4 Four turned copies round each corner fill the plane.",
        "1 方块，一个角在旋转中心上。2 底边弯成一段弧，左边是它绕这个角转 90 度。3 顶边反方向弯，右边是它绕对角转 90 度。4 每个角四块转着拼满平面。");
    add("escher_hex", "Shifted hexagon", "平移变形六边", "deformed", false, false,
        "1 A honeycomb. 2 Replace three sides in a row of one hexagon by S curves of two arcs. 3 Each opposite side is the same curve moved: every tile the same, interlocking.",
        "1 蜂巢格。2 把一个六边形相连的三条边换成两段弧的 S 形。3 每条对边是同一条曲线平移：每块一样，互相咬合。");
    // weaves
    add("weave_plain", "Plain weave", "平纹编织", "weave", false, false,
        "1 Strips across and strips up, each 0.8 of a repeat wide, one repeat apart. 2 At each crossing one strip goes over, the other under, changing every crossing: the edges of the strip underneath stop at the strip above.",
        "1 横向和竖向的条，宽 0.8 个单位、相距一个单位。2 每个交点一条在上、一条在下，逐个交替：下面那条的边线在上面那条处断开。");
    add("weave_wavy", "Wavy weave", "伪编织", "weave", false, false,
        "1 Waves of half circles across, two to a repeat, the second half a repeat along. 2 The same waves upright. 3 Their crossings read as threads going over and under.",
        "1 半圆连成的横向波，每个单位两条，第二条错开半个单位。2 竖向一样的波。3 交叉处读起来像线一上一下。");
    // random and grown
    add("voronoi", "Voronoi", "泰森纹", "random", false, true,
        "1 Scatter points, one to a repeat squared (seeded). 2 Move each to the middle of its cell twice (evened). 3 Each cell: the points nearer its own than to any other, cut by the half-way lines.",
        "1 撒点，每个单位见方一个（种子决定）。2 每个点挪到自己格子的中心，做两次（匀开）。3 每格是离它比离别的点都近的地方，由两点的中垂线切出来。");
    add("pebbles", "Pebbles", "鹅卵石纹", "random", false, true,
        "1 Voronoi cells. 2 Shrink each towards its middle by a gap. 3 Round it: a smooth closed curve on its corners as control points.",
        "1 泰森格。2 每格向中心缩一个缝宽。3 以它的角为控制点作光滑闭合曲线：卵石。");
    add("ice_crack", "Cracked ice", "冰裂纹", "random", false, true,
        "1 Start with the whole rectangle. 2 Cut the biggest piece by a straight line through near its middle at a random angle (seeded); keep cuts that leave both parts a fair size. 3 Repeat until the pieces are about a repeat across.",
        "1 从整个矩形开始。2 把最大的一块用一条过其中心附近、角度随机（种子）的直线切开；两边都不能太小。3 切到每块约一个单位大小。");
    add("shattered", "Shattered triangles", "破碎三角", "random", false, true,
        "1 A triangle grid. 2 Some triangles (seeded) split into three at their middle, or four at their sides' midpoints, or two by a median; some of the pieces split again.",
        "1 三角格。2 一部分三角（种子）从中心分成三块，或按边中点分成四块，或按中线分两块；有的再分一次。");
    add("ashlar", "Coursed stone", "乱石墙", "random", false, true,
        "1 Courses of random height (0.6 to 1.2 of a repeat) up the wall, the last one fitted. 2 Each course cut into stones of random length (1 to 2.5 repeats); joints of neighbouring courses fall where they fall.",
        "1 一皮皮往上，每皮高 0.6 到 1.2 个单位（随机），最后一皮正好到顶。2 每皮切成长 1 到 2.5 个单位的石块。");
    add("maze", "Maze", "迷宫", "random", false, true,
        "1 A grid of rooms one repeat across. 2 From a room, go to a random unvisited neighbour, opening the wall between; when there is none, step back (seeded). 3 The walls left standing, an opening at the bottom left and the top right: one path between any two rooms.",
        "1 一个单位见方的房间格。2 从一个房间随机走到没去过的邻房，打通中间的墙；走不动就退回（种子）。3 剩下的墙，左下和右上各开一个口：任两间房之间只有一条路。");
    add("veins", "Veins", "叶脉纹", "growth", false, true,
        "1 A midrib along the middle. 2 Scatter attraction points (seeded). 3 Every step, each point pulls its nearest vein end within reach; each pulled end grows a short step towards the mean of its points; points a vein reaches are used up. 4 Until no point is left in reach.",
        "1 中间一条主脉。2 撒吸引点（种子）。3 每一步，每个吸引点拉一下够得着的最近的脉梢；被拉的脉梢朝这些点的平均方向长一小步；脉长到的点就用掉。4 直到没有够得着的点。");
    add("growth", "Growth", "生长纹", "growth", false, true,
        "1 A few roots along the bottom. 2 Attraction points over the whole rectangle (seeded). 3 The same growing rule as veins: branches reach up and spread like coral or a tree.",
        "1 底边几个根。2 整个矩形撒吸引点（种子）。3 和叶脉同样的生长规则：枝向上、向外长，像珊瑚或树。");
    // wallpaper groups
    struct G {
        const char* id;
        const char* en;
        const char* zh;
    };
    for (const G& g : {G{"p1", "moved only", "只平移"}, G{"p2", "half turns", "半周旋转"}, G{"pm", "mirrors", "镜像"}, G{"pg", "glides", "滑移"},
                       G{"cm", "mirrors with glides between", "镜像加中间的滑移"}, G{"pmm", "mirrors both ways", "两向镜像"},
                       G{"pmg", "mirrors one way, glides the other", "一向镜像一向滑移"}, G{"pgg", "glides both ways", "两向滑移"},
                       G{"cmm", "mirrors both ways, centred", "两向镜像（带心）"}, G{"p4", "quarter turns", "四分之一旋转"},
                       G{"p4m", "quarter turns and mirrors through them", "四重旋转加过中心的镜像"}, G{"p4g", "quarter turns, mirrors off the centres", "四重旋转加不过中心的镜像"},
                       G{"p3", "third turns", "三分之一旋转"}, G{"p3m1", "third turns, every centre on a mirror", "三重旋转，每个中心都在镜线上"},
                       G{"p31m", "third turns, mirrors through some centres", "三重旋转，镜线只过一部分中心"}, G{"p6", "sixth turns", "六分之一旋转"},
                       G{"p6m", "sixth turns and mirrors", "六重旋转加镜像"}}) {
        const std::string id = std::string("wallpaper.") + g.id;
        const std::string rule = std::string("1 A motif (our own small hook, or your curves) in the lattice cell. 2 Copied by the group ") + g.id + " (" + g.en +
                                 ") about the cell's corner. 3 The copies repeated over the lattice (" +
                                 (std::string(g.id).find('3') != std::string::npos || std::string(g.id).find('6') != std::string::npos ? "triangular" :
                                  std::string(g.id).find('4') != std::string::npos ? "square" : "rectangular") + ").";
        const std::string ruleZh = std::string("1 格子里一个母题（我们自己的小钩，或你给的曲线）。2 按 ") + g.id + "（" + g.zh + "）绕格角复制。3 再按点阵平移铺满。";
        v.push_back({id, std::string("Wallpaper ") + g.id, std::string("壁纸群 ") + g.id, "wallpaper", rule, ruleZh, false, false});
    }
    add("custom", "Custom pattern", "自定义纹样", "custom", false, false,
        "1 Your motif (curves, or our own hook). 2 Laid out by the rule: a wallpaper group (p1 ... p6m), rotation:N (N turned copies round each lattice point), brick (each row half along) or halfdrop (each column half up).",
        "1 你的母题（曲线，或我们的小钩）。2 按规则排：壁纸群（p1 … p6m）、rotation:N（每个格点 N 个旋转副本）、brick（每行错半个）或 halfdrop（每列错半个）。");
    return v;
}

// ---------------------------------------------------------------- cells (one repeat across is 1)

struct Cell {
    std::vector<ProductCurve> curves;
    Vec2 e1{1, 0}, e2{0, 1};
};

Cell gridCell(double h = 1) { return Cell{{}, {1, 0}, {0, h}}; }
Cell hexCell() { return Cell{{}, {1, 0}, {0.5, kRoot3 / 2}}; }

Vec2 rot(Vec2 p, double a) { return {p.x * std::cos(a) - p.y * std::sin(a), p.x * std::sin(a) + p.y * std::cos(a)}; }

// An arc from P to Q bulging `h` to the left of P->Q (h < 0: to the right); a segment when h is 0.
ProductCurve bulge(Vec2 P, Vec2 Q, double h)
{
    const double c = len(Q - P);
    if (std::abs(h) < 1e-9 * c) return segment(P, Q);
    const double ah = std::abs(h), r = (c * c / 4 + ah * ah) / (2 * ah);
    const Vec2 m = (P + Q) * 0.5, d = unit(Q - P), left{-d.y, d.x};
    const Vec2 side = left * (h > 0 ? 1.0 : -1.0);
    const Vec2 apex = m + side * ah, C = m - side * (r - ah);
    const double a0 = std::atan2(P.y - C.y, P.x - C.x), a1 = std::atan2(Q.y - C.y, Q.x - C.x);
    double ccw = a1 - a0;
    while (ccw <= 0) ccw += 2 * kPi;
    while (ccw > 2 * kPi) ccw -= 2 * kPi;
    const double cw = ccw - 2 * kPi;
    // the way round that passes the apex
    const Vec2 viaCcw = C + polar(r, a0 + ccw / 2);
    return arc(C, r, a0, len(viaCcw - apex) < len(C + polar(r, a0 + cw / 2) - apex) ? ccw : cw);
}

// An S of two arcs from P to Q: the first half bulging left by h, the second right.
void sCurve(std::vector<ProductCurve>& out, Vec2 P, Vec2 Q, double h)
{
    const Vec2 m = (P + Q) * 0.5;
    out.push_back(bulge(P, m, h));
    out.push_back(bulge(m, Q, -h));
}

// n foils touching each other and the circle (c, R), their outer arcs only (batch 47's foil ring).
void foilRing(std::vector<ProductCurve>& out, Vec2 c, double R, int n, double turn = 0)
{
    const double s = std::sin(kPi / n), r = R * s / (1 + s), d = R - r;
    for (int k = 0; k < n; ++k) {
        const double phi = turn + 2 * kPi * k / n;
        out.push_back(arc(c + polar(d, phi), r, phi - kPi / 2 - kPi / n, kPi + 2 * kPi / n));
    }
}

void starOutline(std::vector<ProductCurve>& out, Vec2 c, int n, double R, double rho, double turn = 0)
{
    std::vector<Vec2> p;
    for (int k = 0; k < n; ++k) {
        p.push_back(c + polar(R, turn + 2 * kPi * k / n));
        p.push_back(c + polar(rho, turn + 2 * kPi * (k + 0.5) / n));
    }
    polyline(out, p, true);
}

void regularPolygon(std::vector<ProductCurve>& out, Vec2 c, int n, double R, double turn)
{
    std::vector<Vec2> p;
    for (int k = 0; k < n; ++k) p.push_back(c + polar(R, turn + 2 * kPi * k / n));
    polyline(out, p, true);
}

// Every two points `a` apart (pairs once), as segments.
void unitEdges(std::vector<ProductCurve>& out, const std::vector<Vec2>& pts, double a)
{
    for (size_t i = 0; i < pts.size(); ++i)
        for (size_t j = i + 1; j < pts.size(); ++j)
            if (std::abs(len(pts[i] - pts[j]) - a) < 1e-6) out.push_back(segment(pts[i], pts[j]));
}

std::vector<Vec2> dedupe(const std::vector<Vec2>& pts)
{
    std::vector<Vec2> out;
    for (const Vec2& p : pts) {
        bool seen = false;
        for (const Vec2& q : out) seen = seen || len(p - q) < 1e-7;
        if (!seen) out.push_back(p);
    }
    return out;
}

// The wallpaper groups' operations about the cell's corner (cell units), and their lattice.
struct GroupOps {
    std::vector<tracery::Affine2> ops;
    Vec2 e1{1, 0}, e2{0, 1};
    bool hex = false;
};

tracery::Affine2 aff(double a, double b, double c, double d, double tx = 0, double ty = 0)
{
    tracery::Affine2 t;
    t.a = a, t.b = b, t.c = c, t.d = d, t.tx = tx, t.ty = ty;
    return t;
}
tracery::Affine2 turn(double ang) { return aff(std::cos(ang), -std::sin(ang), std::sin(ang), std::cos(ang)); }
tracery::Affine2 mirrorAt(double ang) { return aff(std::cos(2 * ang), std::sin(2 * ang), std::sin(2 * ang), -std::cos(2 * ang)); }

std::optional<GroupOps> groupOps(const std::string& g)
{
    GroupOps G;
    const auto I = aff(1, 0, 0, 1);
    if (g == "p1") G.ops = {I};
    else if (g == "p2") G.ops = {I, aff(-1, 0, 0, -1)};
    else if (g == "pm") G.ops = {I, aff(-1, 0, 0, 1)};
    else if (g == "pg") G.ops = {I, aff(-1, 0, 0, 1, 0, 0.5)};
    else if (g == "cm") G.ops = {I, aff(-1, 0, 0, 1), aff(1, 0, 0, 1, 0.5, 0.5), aff(-1, 0, 0, 1, 0.5, 0.5)};
    else if (g == "pmm") G.ops = {I, aff(-1, 0, 0, 1), aff(1, 0, 0, -1), aff(-1, 0, 0, -1)};
    else if (g == "pmg") G.ops = {I, aff(-1, 0, 0, -1), aff(-1, 0, 0, 1, 0.5, 0), aff(1, 0, 0, -1, 0.5, 0)};
    else if (g == "pgg") G.ops = {I, aff(-1, 0, 0, -1), aff(-1, 0, 0, 1, 0.5, 0.5), aff(1, 0, 0, -1, 0.5, 0.5)};
    else if (g == "cmm") {
        for (const auto& o : {I, aff(-1, 0, 0, 1), aff(1, 0, 0, -1), aff(-1, 0, 0, -1)}) {
            G.ops.push_back(o);
            auto t = o;
            t.tx += 0.5, t.ty += 0.5;
            G.ops.push_back(t);
        }
    } else if (g == "p4" || g == "p4m" || g == "p4g") {
        for (int k = 0; k < 4; ++k) G.ops.push_back(turn(k * kPi / 2));
        if (g == "p4m")
            for (int k = 0; k < 4; ++k) G.ops.push_back(turn(k * kPi / 2).then(mirrorAt(kPi / 4)));
        if (g == "p4g") {
            const auto M = aff(0, -1, -1, 0, 0.5, 0.5);  // the mirror x + y = 1/2
            for (int k = 0; k < 4; ++k) G.ops.push_back(turn(k * kPi / 2).then(M));
        }
    } else if (g == "p3" || g == "p3m1" || g == "p31m" || g == "p6" || g == "p6m") {
        G.hex = true, G.e2 = {0.5, kRoot3 / 2};
        const int n = (g == "p6" || g == "p6m") ? 6 : 3;
        for (int k = 0; k < n; ++k) G.ops.push_back(turn(2 * kPi * k / n));
        if (g == "p3m1" || g == "p31m" || g == "p6m") {
            const double first = g == "p3m1" ? kPi / 6 : 0;
            const int m = g == "p6m" ? 6 : 3;
            for (int k = 0; k < m; ++k) G.ops.push_back(mirrorAt(first + kPi * k / (g == "p6m" ? 6 : 3)));
        }
    } else {
        return std::nullopt;
    }
    return G;
}

// Our own small motif: a hook of three quarters of a circle and a stroke, in the unit square (not symmetric any way).
std::vector<ProductCurve> defaultMotif()
{
    std::vector<ProductCurve> m;
    m.push_back(arc({0.4, 0.55}, 0.3, -kPi / 2, 1.5 * kPi));
    m.push_back(segment({0.4, 0.25}, {1.0, 0.25}));
    m.push_back(segment({1.0, 0.25}, {0.85, 0.0}));
    return m;
}

// The motif fitted into the box (lower-left `at`, `size` across its longer side).
std::vector<ProductCurve> fitMotif(const std::vector<ProductCurve>& motif, Vec2 at, double size)
{
    const tracery::Box2 b = tracery::boxOf(motif);
    const double k = size / std::max({b.width(), b.height(), 1e-12});
    return placed(placed(motif, 1, {-b.x0, -b.y0}), k, at);
}

Cell wallpaperCell(const std::string& g, const std::vector<ProductCurve>& motif)
{
    Cell c;
    auto G = groupOps(g);
    if (!G) return c;
    c.e1 = G->e1, c.e2 = G->e2;
    const auto m = G->hex ? fitMotif(motif.empty() ? defaultMotif() : motif, {0.12, 0.04}, 0.2) : fitMotif(motif.empty() ? defaultMotif() : motif, {0.06, 0.07}, 0.2);
    for (const auto& op : G->ops)
        for (const auto& pc : m) c.curves.push_back(tracery::transformCurve(pc, op));
    return c;
}

std::optional<Cell> customCell(const std::string& rule, const std::vector<ProductCurve>& motif)
{
    const std::string r = lowered(rule.empty() ? std::string("p1") : rule);
    const auto m = motif.empty() ? defaultMotif() : motif;
    if (r.rfind("rotation", 0) == 0) {
        int n = 6;
        if (const auto colon = r.find(':'); colon != std::string::npos) n = std::atoi(r.c_str() + colon + 1);
        if (n < 2 || n > 24) return std::nullopt;
        Cell c;
        const auto mm = fitMotif(m, {0.08, 0.02}, 0.32);
        for (int k = 0; k < n; ++k)
            for (const auto& pc : mm) c.curves.push_back(tracery::transformCurve(pc, turn(2 * kPi * k / n)));
        c.curves = placed(c.curves, 1, {0.5, 0.5});
        return c;
    }
    if (r == "brick" || r == "halfdrop") {
        Cell c;
        c.curves = fitMotif(m, {0.1, 0.1}, 0.8);
        if (r == "brick") c.e2 = {0.5, 1};
        else c.e1 = {1, 0.5};
        return c;
    }
    if (!groupOps(r)) return std::nullopt;
    return wallpaperCell(r, motif);
}

Cell keyCell()
{
    Cell c = gridCell(1);
    const double g = 0.2;
    auto P = [g](double x, double y) { return Vec2{x * g, y * g}; };
    c.curves.push_back(segment(P(0, 0), P(5, 0)));
    c.curves.push_back(segment(P(0, 5), P(5, 5)));
    polyline(c.curves, {P(4, 0), P(4, 4), P(0, 4), P(0, 1), P(3, 1), P(3, 3), P(1, 3), P(1, 2), P(2, 2)});
    return c;
}

Cell keyAlternatingCell()
{
    Cell c = gridCell(1.8);
    const double g = 0.2;
    auto P = [g](double x, double y) { return Vec2{x * g, y * g}; };
    c.curves.push_back(segment(P(0, 0), P(5, 0)));
    c.curves.push_back(segment(P(0, 9), P(5, 9)));
    const std::vector<Vec2> sp = {P(4, 0), P(4, 4), P(0, 4), P(0, 1), P(3, 1), P(3, 3), P(1, 3), P(1, 2), P(2, 2)};
    polyline(c.curves, sp);
    std::vector<Vec2> top;
    for (const Vec2& p : sp) top.push_back({6.5 * g - p.x, 9 * g - p.y});
    polyline(c.curves, top);
    return c;
}

int turnsFor(double shape) { return 3 + int(std::lround(std::clamp(shape, 0.0, 1.0) * 4)); }

Cell roundKeyCell(double shape)
{
    const double r = 0.42, h = 2 * r + 0.1;
    Cell c = gridCell(h);
    const int n = turnsFor(shape);
    c.curves.push_back(segment({0, 0}, {1, 0}));
    c.curves.push_back(segment({0, h}, {1, h}));
    for (auto& a : spiral({0.5, r}, r, -kPi / 2, +1, r / (n + 0.6), n)) c.curves.push_back(a);
    return c;
}

// The crossing tangent of two equal circles: the touching points (on c1, on c2).
std::pair<Vec2, Vec2> innerTangent(Vec2 c1, Vec2 c2, double r, double side)
{
    const Vec2 d = c2 - c1;
    const double D = len(d), al = std::atan2(d.y, d.x);
    const double be = al + side * std::acos(std::clamp(2 * r / D, -1.0, 1.0));
    const Vec2 n = polar(1, be);
    return {c1 + n * r, c2 - n * r};
}

// The spiral entered at T on circle (C, r) travelling along u: it continues the line's turn smoothly.
std::vector<ProductCurve> spiralFrom(Vec2 C, double r, Vec2 T, Vec2 u, double step, int halfTurns)
{
    const double a0 = std::atan2(T.y - C.y, T.x - C.x);
    const Vec2 ccw{-std::sin(a0), std::cos(a0)};
    const int dir = dot(ccw, u) >= 0 ? 1 : -1;
    return spiral(C, r, a0, dir, step, halfTurns);
}

Cell cloudCell(double shape)
{
    Cell c = gridCell(0.62);
    const double r = 0.2;
    const Vec2 c1{0.28, 0.34}, c2{0.72, 0.28};
    const auto [t1, t2] = innerTangent(c1, c2, r, +1);
    c.curves.push_back(segment(t1, t2));
    const int n = turnsFor(shape);
    for (auto& a : spiralFrom(c1, r, t1, unit(t1 - t2), r / (n + 0.6), n)) c.curves.push_back(a);
    for (auto& a : spiralFrom(c2, r, t2, unit(t2 - t1), r / (n + 0.6), n)) c.curves.push_back(a);
    return c;
}

Cell runningScrollCell(double shape)
{
    Cell c = gridCell(0.64);
    const double r = 0.26;
    const Vec2 C{0.5, 0.32}, N{1.5, 0.32};
    const auto [out, in] = innerTangent(C, N, r, -1);  // leaving low on this circle, arriving high on the next
    c.curves.push_back(segment(out, in));
    // this circle: arriving where the previous line comes in (the next one's arrival, moved back a repeat)
    const Vec2 arrive = in - Vec2{1, 0};
    const Vec2 u = unit(in - out);
    const double aIn = std::atan2(arrive.y - C.y, arrive.x - C.x), aOut = std::atan2(out.y - C.y, out.x - C.x);
    const Vec2 ccw{-std::sin(aIn), std::cos(aIn)};
    const int dir = dot(ccw, u) >= 0 ? 1 : -1;
    double sw = aOut - aIn;
    if (dir > 0)
        while (sw <= 0) sw += 2 * kPi;
    else
        while (sw >= 0) sw -= 2 * kPi;
    c.curves.push_back(arc(C, r, aIn, sw));
    const int n = turnsFor(shape);
    const double d = r / (n + 1.2);
    const Vec2 n0 = unit(out - C);
    for (auto& a : spiral(C + n0 * d, r - d, aOut, dir, d, n)) c.curves.push_back(a);
    return c;
}

Cell squareWaveCell()
{
    Cell c = gridCell(0.7);
    c.curves.push_back(segment({0, 0}, {1, 0}));
    c.curves.push_back(segment({0, 0.7}, {1, 0.7}));
    polyline(c.curves, {{0, 0.15}, {0.5, 0.15}, {0.5, 0.55}, {1, 0.55}, {1, 0.15}});
    return c;
}

Cell zigzagCell()
{
    Cell c = gridCell(1);
    polyline(c.curves, {{0, 0.1}, {0.5, 0.5}, {1, 0.1}});
    polyline(c.curves, {{0, 0.45}, {0.5, 0.85}, {1, 0.45}});
    return c;
}

Cell waveLinesCell()
{
    Cell c = gridCell(0.35);
    c.curves.push_back(arc({0.25, 0}, 0.25, kPi, -kPi));
    c.curves.push_back(arc({0.75, 0}, 0.25, kPi, kPi));
    return c;
}

Cell chainRingsCell()
{
    Cell c = gridCell(1.3);
    c.curves.push_back(arc({0.5, 0.65}, 0.6, 0, 2 * kPi));
    c.curves.back().full = true;
    return c;
}

Cell scalesCell()
{
    Cell c{{}, {1, 0}, {0.5, 0.5}};
    c.curves.push_back(arc({0.5, 0.5}, 0.5, kPi, kPi));
    return c;
}

Cell squaresCell()
{
    Cell c = gridCell(1);
    c.curves.push_back(segment({0, 0}, {1, 0}));
    c.curves.push_back(segment({0, 0}, {0, 1}));
    return c;
}

Cell brickCell()
{
    Cell c = gridCell(1);
    c.curves.push_back(segment({0, 0}, {1, 0}));
    c.curves.push_back(segment({0, 0.5}, {1, 0.5}));
    c.curves.push_back(segment({0, 0}, {0, 0.5}));
    c.curves.push_back(segment({0.5, 0.5}, {0.5, 1}));
    return c;
}

Cell basketCell()
{
    Cell c = gridCell(1);
    c.curves.push_back(segment({0, 0}, {1, 0}));
    c.curves.push_back(segment({0, 0.5}, {1, 0.5}));
    c.curves.push_back(segment({0, 0}, {0, 1}));
    c.curves.push_back(segment({0.5, 0}, {0.5, 1}));
    for (int bx = 0; bx < 2; ++bx)
        for (int by = 0; by < 2; ++by) {
            const double x0 = 0.5 * bx, y0 = 0.5 * by;
            const bool across = (bx + by) % 2 == 0;
            for (int k = 1; k < 3; ++k) {
                const double t = k / 6.0;
                if (across) c.curves.push_back(segment({x0, y0 + t}, {x0 + 0.5, y0 + t}));
                else c.curves.push_back(segment({x0 + t, y0}, {x0 + t, y0 + 0.5}));
            }
        }
    return c;
}

Cell herringboneCell()
{
    // bricks 2 x 1 stepping along (1, 1), the second lattice vector (-2, 2); turned -45 degrees and scaled so the
    // repeat across is 1
    std::vector<ProductCurve> raw;
    polyline(raw, {{0, 0}, {2, 0}, {2, 1}, {0, 1}}, true);
    polyline(raw, {{0, 1}, {1, 1}, {1, 3}, {0, 3}}, true);
    const double k = 1 / std::sqrt(2.0);
    Cell c;
    const auto t = turn(-kPi / 4);
    for (auto& pc : raw) {
        auto q = tracery::transformCurve(pc, t);
        c.curves.push_back(tracery::transformCurve(q, aff(k, 0, 0, k)));
    }
    c.e1 = {1, 0}, c.e2 = {0, 2};
    return c;
}

Cell lozengeCell()
{
    Cell c{{}, {1, 0}, {0.5, 0.75}};
    c.curves.push_back(segment({0, 0}, {0.5, 0.75}));
    c.curves.push_back(segment({0.5, 0.75}, {1, 0}));
    return c;
}

Cell trianglesCell()
{
    Cell c = hexCell();
    c.curves.push_back(segment({0, 0}, {1, 0}));
    c.curves.push_back(segment({0, 0}, {0.5, kRoot3 / 2}));
    c.curves.push_back(segment({1, 0}, {0.5, kRoot3 / 2}));
    return c;
}

// Pointy-topped hexagons on the lattice (1, 0), (1/2, sqrt3/2): side 1/sqrt3, corners at 30 + 60k degrees.
std::vector<Vec2> hexCorners(Vec2 c)
{
    std::vector<Vec2> p;
    for (int k = 0; k < 6; ++k) p.push_back(c + polar(1 / kRoot3, kPi / 6 + k * kPi / 3));
    return p;
}

Cell honeycombCell()
{
    Cell c = hexCell();
    const auto p = hexCorners({0, 0});
    polyline(c.curves, {p[0], p[1], p[2], p[3]});
    return c;
}

Cell diagridCell()
{
    Cell c = gridCell(1.6);
    c.curves.push_back(segment({0, 0}, {0.5, 0.8}));
    c.curves.push_back(segment({0.5, 0.8}, {1, 0}));
    c.curves.push_back(segment({0.5, 0.8}, {1, 1.6}));
    c.curves.push_back(segment({0.5, 0.8}, {0, 1.6}));
    c.curves.push_back(segment({0, 0}, {1, 0}));
    return c;
}

Cell windowLatticeCell()
{
    Cell c = gridCell(1);
    for (int bx = 0; bx < 2; ++bx)
        for (int by = 0; by < 2; ++by) {
            const double x0 = 0.5 * bx, y0 = 0.5 * by, s = 0.5;
            c.curves.push_back(segment({x0, y0}, {x0 + s, y0}));
            c.curves.push_back(segment({x0, y0}, {x0, y0 + s}));
            const bool across = (bx + by) % 2 == 0;
            const double hw = across ? 0.2 * s : 0.15 * s, hh = across ? 0.15 * s : 0.2 * s;
            const Vec2 m{x0 + s / 2, y0 + s / 2};
            polyline(c.curves, {{m.x - hw, m.y - hh}, {m.x + hw, m.y - hh}, {m.x + hw, m.y + hh}, {m.x - hw, m.y + hh}}, true);
            c.curves.push_back(segment({m.x, y0}, {m.x, m.y - hh}));
            c.curves.push_back(segment({m.x, m.y + hh}, {m.x, y0 + s}));
            c.curves.push_back(segment({x0, m.y}, {m.x - hw, m.y}));
            c.curves.push_back(segment({m.x + hw, m.y}, {x0 + s, m.y}));
        }
    return c;
}

Cell linkedCirclesCell()
{
    Cell c = gridCell(1);
    for (Vec2 p : {Vec2{0, 0}, Vec2{0.5, 0.5}}) {
        c.curves.push_back(arc(p, 0.5, 0, 2 * kPi));
        c.curves.back().full = true;
    }
    return c;
}

Cell sixPetalCell()
{
    Cell c = hexCell();
    c.curves.push_back(arc({0, 0}, 1, 0, 2 * kPi));
    c.curves.back().full = true;
    return c;
}

Cell quatrefoilCell()
{
    Cell c = squaresCell();
    const double R = 0.42;
    c.curves.push_back(arc({0.5, 0.5}, R, 0, 2 * kPi));
    c.curves.back().full = true;
    foilRing(c.curves, {0.5, 0.5}, R, 4, 0);
    return c;
}

Cell trefoilCell()
{
    Cell c = hexCell();
    const double R = 0.47;
    c.curves.push_back(arc({0, 0}, R, 0, 2 * kPi));
    c.curves.back().full = true;
    foilRing(c.curves, {0, 0}, R, 3, kPi / 2);
    return c;
}

Cell star8Cell()
{
    Cell c = gridCell(1);
    const double R = 0.5;
    starOutline(c.curves, {0, 0}, 8, R, R * std::cos(kPi / 4) / std::cos(kPi / 8));
    return c;
}

Cell star6Cell()
{
    Cell c = hexCell();
    const double R = 0.5;
    starOutline(c.curves, {0, 0}, 6, R, R / kRoot3);
    return c;
}

Cell octagonSquareCell()
{
    Cell c = gridCell(1);
    const double a = 1 / (1 + std::sqrt(2.0)), h = 0.5;
    polyline(c.curves, {{a / 2, -h}, {h, -a / 2}, {h, a / 2}, {a / 2, h}, {-a / 2, h}, {-h, a / 2}, {-h, -a / 2}, {-a / 2, -h}}, true);
    return c;
}

Cell truncatedHexCell()
{
    Cell c = hexCell();
    const double ap = 0.5, Rc = ap / std::cos(kPi / 12);
    regularPolygon(c.curves, {0, 0}, 12, Rc, kPi / 12);
    return c;
}

Cell rhombitrihexCell()
{
    Cell c = hexCell();
    const double a = 1 / (1 + kRoot3);
    regularPolygon(c.curves, {0, 0}, 6, a, kPi / 6);
    for (int k = 0; k < 3; ++k) {
        const double phi = k * kPi / 3;
        const Vec2 B = polar(1, phi);
        for (double s : {-1.0, 1.0}) {
            const Vec2 pa = polar(a, phi + s * kPi / 6), pb = B + polar(a, phi + kPi - s * kPi / 6);
            c.curves.push_back(segment(pa, pb));
        }
    }
    return c;
}

Cell snubSquareCell()
{
    Cell c = gridCell(1);
    const double a = std::sqrt(2.0) / (1 + kRoot3), R = a / std::sqrt(2.0);
    std::vector<Vec2> pts;
    for (int i = -1; i <= 1; ++i)
        for (int j = -1; j <= 1; ++j)
            for (int k = 0; k < 4; ++k) {
                pts.push_back(Vec2{double(i), double(j)} + polar(R, kPi / 3 + k * kPi / 2));
                pts.push_back(Vec2{i + 0.5, j + 0.5} + polar(R, kPi / 6 + k * kPi / 2));
            }
    std::vector<ProductCurve> all;
    unitEdges(all, dedupe(pts), a);
    // keep the edges whose middle falls in the cell [0,1)^2 (the lattice repeats them)
    for (auto& e : all) {
        const Vec2 m = (e.p0 + e.p1) * 0.5;
        if (m.x >= -1e-9 && m.x < 1 - 1e-9 && m.y >= -1e-9 && m.y < 1 - 1e-9) c.curves.push_back(e);
    }
    return c;
}

Cell cairoCell()
{
    Cell c = gridCell(1);
    const double q = 0.5, L = (std::sqrt(7.0) - 1) / 3 * q;  // 3L^2 + 2L - 2 = 0 for a side of 1
    for (int bx = 0; bx < 2; ++bx)
        for (int by = 0; by < 2; ++by) {
            const double x0 = q * bx, y0 = q * by, x1 = x0 + q, y1 = y0 + q;
            const Vec2 m{x0 + q / 2, y0 + q / 2};
            if ((bx + by) % 2 == 0) {
                const Vec2 l{m.x - L / 2, m.y}, r{m.x + L / 2, m.y};
                c.curves.push_back(segment(l, r));
                c.curves.push_back(segment(l, {x0, y0}));
                c.curves.push_back(segment(l, {x0, y1}));
                c.curves.push_back(segment(r, {x1, y0}));
                c.curves.push_back(segment(r, {x1, y1}));
            } else {
                const Vec2 b{m.x, m.y - L / 2}, t{m.x, m.y + L / 2};
                c.curves.push_back(segment(b, t));
                c.curves.push_back(segment(b, {x0, y0}));
                c.curves.push_back(segment(b, {x1, y0}));
                c.curves.push_back(segment(t, {x0, y1}));
                c.curves.push_back(segment(t, {x1, y1}));
            }
        }
    return c;
}

Cell pentagonHouseCell()
{
    const double h1 = 0.5, h2 = 0.5, P = 2 * h1 + h2;
    Cell c = gridCell(P);
    c.curves.push_back(segment({0, 0}, {1, 0}));
    c.curves.push_back(segment({0, 0}, {0, h1}));
    polyline(c.curves, {{0, h1}, {0.5, h1 + h2}, {1, h1}});
    c.curves.push_back(segment({0.5, h1 + h2}, {0.5, P}));
    return c;
}

Cell pentagonSplitCell()
{
    Cell c = honeycombCell();
    const double ap = 0.5;
    c.curves.push_back(segment({-ap, 0}, {ap, 0}));
    return c;
}

Cell escherShiftCell(double shape)
{
    Cell c = gridCell(1);
    const double h = 0.06 + 0.16 * std::clamp(shape, 0.0, 1.0);
    sCurve(c.curves, {0, 0}, {1, 0}, h);
    sCurve(c.curves, {0, 0}, {0, 1}, -h * 0.8);
    return c;
}

Cell escherTurnCell(double shape)
{
    // tiles of side 1 round 4-fold centres at the lattice points (spacing 2), scaled to a repeat of 1
    const double h = 0.08 + 0.2 * std::clamp(shape, 0.0, 1.0);
    std::vector<ProductCurve> tile;
    const ProductCurve e = bulge({0, 0}, {1, 0}, h), f = bulge({0, 1}, {1, 1}, h);
    tile.push_back(e);
    tile.push_back(tracery::transformCurve(e, turn(kPi / 2)));
    tile.push_back(f);
    tracery::Affine2 about11 = aff(1, 0, 0, 1, -1, -1).then(turn(kPi / 2)).then(aff(1, 0, 0, 1, 1, 1));
    tile.push_back(tracery::transformCurve(f, about11));
    Cell c;
    for (int k = 0; k < 4; ++k)
        for (const auto& pc : tile) c.curves.push_back(tracery::transformCurve(tracery::transformCurve(pc, turn(k * kPi / 2)), aff(0.5, 0, 0, 0.5)));
    c.e1 = {1, 0}, c.e2 = {0, 1};
    return c;
}

Cell escherHexCell(double shape)
{
    Cell c = hexCell();
    const auto p = hexCorners({0, 0});
    const double h = (0.04 + 0.1 * std::clamp(shape, 0.0, 1.0));
    sCurve(c.curves, p[0], p[1], h);
    sCurve(c.curves, p[1], p[2], h);
    sCurve(c.curves, p[2], p[3], h);
    return c;
}

Cell weaveWavyCell()
{
    Cell c = gridCell(1);
    for (double y : {0.0, 0.5}) {
        const double ph = y > 0 ? 0.5 : 0;
        c.curves.push_back(arc({0.25 + ph, y}, 0.25, kPi, -kPi));
        c.curves.push_back(arc({0.75 + ph, y}, 0.25, kPi, kPi));
    }
    for (double x : {0.25, 0.75}) {
        const double ph = x > 0.5 ? 0.5 : 0;
        c.curves.push_back(arc({x, 0.25 + ph}, 0.25, -kPi / 2, kPi));
        c.curves.push_back(arc({x, 0.75 + ph}, 0.25, -kPi / 2, -kPi));
    }
    return c;
}

std::optional<Cell> cellFor(const std::string& id, const PatternSettings& s)
{
    if (id == "key") return keyCell();
    if (id == "key_alternating") return keyAlternatingCell();
    if (id == "round_key") return roundKeyCell(s.shape);
    if (id == "cloud_scroll") return cloudCell(s.shape);
    if (id == "running_scroll") return runningScrollCell(s.shape);
    if (id == "square_wave") return squareWaveCell();
    if (id == "zigzag") return zigzagCell();
    if (id == "wave_lines") return waveLinesCell();
    if (id == "chain_rings") return chainRingsCell();
    if (id == "scales") return scalesCell();
    if (id == "squares") return squaresCell();
    if (id == "brick") return brickCell();
    if (id == "basket") return basketCell();
    if (id == "herringbone") return herringboneCell();
    if (id == "lozenge") return lozengeCell();
    if (id == "triangles") return trianglesCell();
    if (id == "honeycomb") return honeycombCell();
    if (id == "diagrid") return diagridCell();
    if (id == "window_lattice") return windowLatticeCell();
    if (id == "linked_circles") return linkedCirclesCell();
    if (id == "six_petal") return sixPetalCell();
    if (id == "quatrefoil") return quatrefoilCell();
    if (id == "trefoil") return trefoilCell();
    if (id == "star8") return star8Cell();
    if (id == "star6") return star6Cell();
    if (id == "octagon_square") return octagonSquareCell();
    if (id == "truncated_hex") return truncatedHexCell();
    if (id == "rhombitrihex") return rhombitrihexCell();
    if (id == "snub_square") return snubSquareCell();
    if (id == "cairo") return cairoCell();
    if (id == "pentagon_house") return pentagonHouseCell();
    if (id == "pentagon_split") return pentagonSplitCell();
    if (id == "escher_shift") return escherShiftCell(s.shape);
    if (id == "escher_turn") return escherTurnCell(s.shape);
    if (id == "escher_hex") return escherHexCell(s.shape);
    if (id == "weave_wavy") return weaveWavyCell();
    if (id.rfind("wallpaper.", 0) == 0) {
        Cell c = wallpaperCell(id.substr(10), s.motif);
        if (c.curves.empty()) return std::nullopt;
        return c;
    }
    if (id == "custom") return customCell(s.rule, s.motif);
    return std::nullopt;
}

// The cell repeated over [0, W] x [0, H] (cell units scaled by k into the model).
PatternResult tile(const Cell& cell, double k, double W, double H)
{
    PatternResult r;
    r.width = W, r.height = H, r.cell = k * cell.e1.x;
    const tracery::Box2 b = tracery::boxOf(cell.curves);
    // lattice coordinates of the rectangle's corners, widened by the cell's own extent
    const double det = cell.e1.x * cell.e2.y - cell.e1.y * cell.e2.x;
    if (std::abs(det) < 1e-12 || !b.valid()) { r.why = "the cell has no area"; return r; }
    double imin = 1e300, imax = -1e300, jmin = 1e300, jmax = -1e300;
    for (double x : {-b.x1, W / k - b.x0})
        for (double y : {-b.y1, H / k - b.y0}) {
            const double i = (x * cell.e2.y - y * cell.e2.x) / det, j = (cell.e1.x * y - cell.e1.y * x) / det;
            imin = std::min(imin, i), imax = std::max(imax, i), jmin = std::min(jmin, j), jmax = std::max(jmax, j);
        }
    const long long ni = (long long)std::ceil(imax) - (long long)std::floor(imin) + 1, nj = (long long)std::ceil(jmax) - (long long)std::floor(jmin) + 1;
    if (ni * nj * (long long)cell.curves.size() > 400000) { r.why = "too many repeats: make the cell larger or the rectangle smaller"; return r; }
    std::vector<ProductCurve> raw;
    raw.reserve(size_t(ni * nj) * cell.curves.size());
    for (long long j = (long long)std::floor(jmin) - 1; j <= (long long)std::ceil(jmax) + 1; ++j)
        for (long long i = (long long)std::floor(imin) - 1; i <= (long long)std::ceil(imax) + 1; ++i) {
            const Vec2 at = (cell.e1 * double(i) + cell.e2 * double(j)) * k;
            for (const auto& pc : placed(cell.curves, k, at)) {
                tracery::Box2 pb;
                pb.grow(pc);
                if (pb.x1 < -1e-9 * W || pb.x0 > W * (1 + 1e-9) || pb.y1 < -1e-9 * H || pb.y0 > H * (1 + 1e-9)) continue;
                raw.push_back(pc);
            }
        }
    r.lines = clipToRect(tracery::mergeCurves(raw), 0, 0, W, H);
    r.across = int(std::lround(W / (k * cell.e1.x)));
    r.up = int(std::lround(H / (k * std::abs(cell.e2.y))));
    if (r.lines.empty()) r.why = "nothing of the pattern falls inside the rectangle";
    return r;
}

}  // namespace

// ---------------------------------------------------------------- public

ProductCurve segment(Vec2 a, Vec2 b)
{
    ProductCurve c;
    c.isArc = false;
    c.p0 = a, c.p1 = b;
    return c;
}

ProductCurve arc(Vec2 c, double r, double a0, double sweep)
{
    ProductCurve p;
    p.isArc = true;
    p.c = c, p.r = r, p.a0 = a0, p.sweep = sweep;
    p.full = std::abs(std::abs(sweep) - 2 * kPi) < 1e-12;
    return p;
}

std::vector<ProductCurve> spiral(Vec2 c, double r, double a0, int dir, double step, int halfTurns)
{
    std::vector<ProductCurve> out;
    const Vec2 n0 = polar(1, a0);
    for (int k = 0; k < halfTurns; ++k) {
        const double rk = r - k * step;
        if (rk <= step * 0.2) break;
        const Vec2 ck = (k % 2 == 0) ? c : c - n0 * step;
        out.push_back(arc(ck, rk, a0 + k * kPi, dir * kPi));
    }
    return out;
}

const std::vector<PatternInfo>& library()
{
    static const std::vector<PatternInfo> lib = makeLibrary();
    return lib;
}

const std::vector<std::string>& wallpaperGroups()
{
    static const std::vector<std::string> g = {"p1", "p2", "pm", "pg", "cm", "pmm", "pmg", "pgg", "cmm", "p4", "p4m", "p4g", "p3", "p3m1", "p31m", "p6", "p6m"};
    return g;
}

const PatternInfo* findPattern(const std::string& text)
{
    const std::string t = lowered(text);
    if (t.empty()) return nullptr;
    for (const auto& p : library())
        if (lowered(p.id) == t || lowered(p.name) == t || p.nameZh == text) return &p;
    for (const auto& g : wallpaperGroups())
        if (t == g)
            for (const auto& p : library())
                if (p.id == "wallpaper." + g) return &p;
    return nullptr;
}

PatternResult makePattern(const std::string& id, const PatternSettings& s)
{
    PatternResult r;
    const PatternInfo* info = findPattern(id);
    if (!info) { r.why = "no pattern named " + id; return r; }
    if (!(s.cell > 0) || !std::isfinite(s.cell)) { r.why = "the cell must be above 0"; return r; }
    const double W = s.width > 0 ? s.width : s.cell * (info->band ? 8 : 6);
    if (!std::isfinite(W) || W / s.cell > 2000) { r.why = "too many repeats: make the cell larger or the rectangle smaller"; return r; }
    // the patterns made straight over the rectangle
    {
        const double H = s.height > 0 ? s.height : s.cell * 6;
        if (!std::isfinite(H) || H / s.cell > 2000 || (W / s.cell) * (H / s.cell) > 250000) { r.why = "too many repeats: make the cell larger or the rectangle smaller"; return r; }
        if (parts::growPattern(info->id, s, W, H, r)) return r;
    }
    auto cell = cellFor(info->id, s);
    if (!cell) { r.why = info->id == "custom" ? "the rule is a wallpaper group (p1 ... p6m), rotation:N, brick or halfdrop" : "no cell for " + info->id; return r; }
    // a whole number of repeats across the width
    const int across = std::max(1, int(std::lround(W / s.cell)));
    const double k = W / (across * cell->e1.x);
    const double rowH = std::abs(cell->e2.y) * k;
    const double H = s.height > 0 ? s.height : info->band ? rowH : rowH * std::max(1.0, std::round(s.cell * 6 / rowH));
    if (!std::isfinite(H) || H / rowH > 2000) { r.why = "too many repeats: make the cell larger or the rectangle smaller"; return r; }
    return tile(*cell, k, W, H);
}

// ---------------------------------------------------------------- clipping and hiding

namespace {

bool insideRect(Vec2 p, double x0, double y0, double x1, double y1) { return p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1; }

double wrapAngle(double a)
{
    while (a < 0) a += 2 * kPi;
    while (a >= 2 * kPi) a -= 2 * kPi;
    return a;
}

}  // namespace

std::vector<ProductCurve> clipToRect(const std::vector<ProductCurve>& curves, double x0, double y0, double x1, double y1)
{
    const double e = 1e-9 * std::max({1.0, std::abs(x1 - x0), std::abs(y1 - y0)});
    x0 -= e, y0 -= e, x1 += e, y1 += e;
    std::vector<ProductCurve> out;
    for (const auto& c : curves) {
        if (!c.isArc) {
            if (!c.parts.empty()) continue;
            // Liang-Barsky
            double t0 = 0, t1 = 1;
            const double dx = c.p1.x - c.p0.x, dy = c.p1.y - c.p0.y;
            const double p[4] = {-dx, dx, -dy, dy}, q[4] = {c.p0.x - x0, x1 - c.p0.x, c.p0.y - y0, y1 - c.p0.y};
            bool keep = true;
            for (int i = 0; i < 4 && keep; ++i) {
                if (std::abs(p[i]) < 1e-15) {
                    if (q[i] < 0) keep = false;
                } else {
                    const double t = q[i] / p[i];
                    if (p[i] < 0) t0 = std::max(t0, t);
                    else t1 = std::min(t1, t);
                }
            }
            if (!keep || (t1 - t0) * std::hypot(dx, dy) < 1e-7 * std::max({1.0, std::abs(x1 - x0), std::abs(y1 - y0)})) continue;
            out.push_back(segment({c.p0.x + t0 * dx, c.p0.y + t0 * dy}, {c.p0.x + t1 * dx, c.p0.y + t1 * dy}));
            continue;
        }
        // an arc: cut where it crosses the four lines, keep the pieces whose middle is inside
        const double sweep = c.full ? 2 * kPi : c.sweep;
        std::vector<double> ts = {0, 1};
        auto crossX = [&](double X) {
            const double d = (X - c.c.x) / c.r;
            if (std::abs(d) >= 1) return;
            const double a = std::acos(d);
            for (double ang : {a, -a}) {
                double t = wrapAngle(ang - c.a0) / std::abs(sweep);
                if (sweep < 0) t = wrapAngle(c.a0 - ang) / std::abs(sweep);
                if (t > 0 && t < 1) ts.push_back(t);
            }
        };
        auto crossY = [&](double Y) {
            const double d = (Y - c.c.y) / c.r;
            if (std::abs(d) >= 1) return;
            const double a = std::asin(d);
            for (double ang : {a, kPi - a}) {
                double t = wrapAngle(ang - c.a0) / std::abs(sweep);
                if (sweep < 0) t = wrapAngle(c.a0 - ang) / std::abs(sweep);
                if (t > 0 && t < 1) ts.push_back(t);
            }
        };
        crossX(x0), crossX(x1), crossY(y0), crossY(y1);
        std::sort(ts.begin(), ts.end());
        if (ts.size() == 2) {
            const double am = c.a0 + 0.5 * sweep;
            if (insideRect(c.c + polar(c.r, am), x0, y0, x1, y1)) out.push_back(c);
            continue;
        }
        for (size_t i = 0; i + 1 < ts.size(); ++i) {
            if ((ts[i + 1] - ts[i]) * std::abs(sweep) * c.r < 1e-7 * std::max({1.0, std::abs(x1 - x0), std::abs(y1 - y0)})) continue;  // a sliver at a corner
            const double am = c.a0 + 0.5 * (ts[i] + ts[i + 1]) * sweep;
            if (!insideRect(c.c + polar(c.r, am), x0, y0, x1, y1)) continue;
            out.push_back(arc(c.c, c.r, c.a0 + ts[i] * sweep, (ts[i + 1] - ts[i]) * sweep));
        }
    }
    return out;
}

std::vector<ProductCurve> occlude(const std::vector<std::pair<ProductCurve, int>>& curves, int shapes, const std::function<bool(int, Vec2)>& inside)
{
    std::vector<ProductCurve> all;
    all.reserve(curves.size());
    for (const auto& [c, owner] : curves) all.push_back(c);
    std::vector<ProductCurve> kept;
    for (const auto& [piece, src] : tracery::splitCurves(all)) {
        if (src < 0 || size_t(src) >= curves.size()) continue;
        const int owner = curves[size_t(src)].second;
        Vec2 m;
        if (piece.isArc) m = piece.c + polar(piece.r, piece.a0 + 0.5 * (piece.full ? 2 * kPi : piece.sweep));
        else m = (piece.p0 + piece.p1) * 0.5;
        bool hidden = false;
        for (int k = owner + 1; k < shapes && !hidden; ++k) hidden = inside(k, m);
        if (!hidden) kept.push_back(piece);
    }
    return tracery::mergeCurves(kept);
}

// ---------------------------------------------------------------- into the model

namespace {

std::unique_ptr<ON_Curve> curveOn(const ProductCurve& c, const ON_Plane& pl)
{
    auto P = [&](Vec2 p) { return pl.PointAt(p.x, p.y); };
    if (!c.isArc) {
        if (!c.parts.empty()) {
            auto pc = std::make_unique<ON_PolyCurve>();
            for (const auto& part : c.parts)
                if (auto e = curveOn(part, pl)) pc->Append(e.release());
            return pc;
        }
        return std::make_unique<ON_LineCurve>(P(c.p0), P(c.p1));
    }
    ON_Plane cp = pl;
    cp.origin = P(c.c);
    cp.UpdateEquation();
    ON_Circle circ(cp, c.r);
    if (c.full) return std::make_unique<ON_ArcCurve>(circ);
    const double a0 = c.sweep >= 0 ? c.a0 : c.a0 + c.sweep, sw = std::abs(c.sweep);
    ON_Arc a(circ, ON_Interval(a0, a0 + sw));
    auto ac = std::make_unique<ON_ArcCurve>(a);
    if (c.sweep < 0) ac->Reverse();
    return ac;
}

}  // namespace

std::vector<std::unique_ptr<ON_Curve>> toCurves(const PatternResult& r, const ON_Plane& plane, double tol, bool join)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    for (const auto& c : r.lines)
        if (auto g = curveOn(c, plane); g && g->IsValid()) pieces.push_back(std::move(g));
    if (join && pieces.size() > 1 && pieces.size() < 60000) {
        ON_SimpleArray<const ON_Curve*> in;
        for (const auto& p : pieces) in.Append(p.get());
        ON_SimpleArray<ON_Curve*> joined;
        ON_JoinCurves(in, joined, std::max(tol, 1e-9), false);
        bool valid = joined.Count() > 0;
        for (int i = 0; i < joined.Count(); ++i) valid = valid && joined[i] && joined[i]->IsValid();
        for (int i = 0; i < joined.Count(); ++i) {
            if (valid) out.emplace_back(joined[i]);
            else delete joined[i];
        }
        if (valid) pieces.clear();  // else the pieces as they are
    }
    for (auto& p : pieces) out.push_back(std::move(p));
    ON_Xform toPlane;
    toPlane.ChangeBasis(plane, ON_xy_plane);
    for (const auto& s : r.smooth) {
        auto c = std::unique_ptr<ON_Curve>(s->DuplicateCurve());
        c->Transform(toPlane);
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<std::unique_ptr<ON_Curve>> tileCurves(const PatternResult& r, const ON_Plane& plane, int most)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (r.lines.empty() || int(r.lines.size()) > most) return out;
    const tracery::Boundary b = tracery::rectangleBoundary(0, 0, r.width, r.height);
    // lines lying along the rectangle's edge are its own edge already
    std::vector<ProductCurve> cuts;
    const double e = 1e-9 * std::max(r.width, r.height);
    auto onEdge = [&](Vec2 p, Vec2 q) {
        return (std::abs(p.x) < e && std::abs(q.x) < e) || (std::abs(p.y) < e && std::abs(q.y) < e) || (std::abs(p.x - r.width) < e && std::abs(q.x - r.width) < e) ||
               (std::abs(p.y - r.height) < e && std::abs(q.y - r.height) < e);
    };
    for (const auto& c : r.lines)
        if (c.isArc || !onEdge(c.p0, c.p1)) cuts.push_back(c);
    const auto faces = tracery::splitRegion(b.loops, cuts, [](Vec2) { return true; });
    for (const auto& f : faces) {
        if (f.outer.edges.empty()) continue;
        auto pc = std::make_unique<ON_PolyCurve>();
        for (const auto& e : f.outer.edges)
            if (auto g = curveOn(e, plane)) pc->Append(g.release());
        if (pc->Count() > 0) out.push_back(std::move(pc));
    }
    return out;
}

}  // namespace dn::patterns
