// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 68A: the mannequin (see Mannequin.h).
#include "core/SupportFolder.h"
#include "core/Mannequin.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include "core/Cloth.h"
#include "core/Document.h"
#include "core/SubD.h"
#include "core/nodes/Json.h"

namespace dn::garment {

namespace ph = nodes::physics;

// ---- the size table --------------------------------------------------------------------------------------------------------

namespace {

const char* const kBuiltIn =
#include "core/GarmentSizesData.inc"
    ;

std::mutex& mutex()
{
    static std::mutex m;
    return m;
}
std::string& fileOverride()
{
    static std::string f;
    return f;
}
std::vector<SizeRow>& table()
{
    static std::vector<SizeRow> t;
    return t;
}
bool& loaded()
{
    static bool b = false;
    return b;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

std::vector<SizeRow> parse(const std::string& text)
{
    std::vector<SizeRow> out;
    const auto v = json::parse(text);
    if (!v || !v->isObject()) return out;
    if (const json::Value* list = v->get("sizes"))
        for (const auto& e : list->items) {
            SizeRow r;
            r.system = e.str("system"), r.body = lower(e.str("body")), r.size = e.str("size");
            if (r.system.empty() || r.body.empty() || r.size.empty()) continue;
            BodyMeasures& m = r.m;
            m.height = e.num("height", m.height), m.bust = e.num("bust", m.bust), m.waist = e.num("waist", m.waist), m.hip = e.num("hip", m.hip);
            m.shoulder = e.num("shoulder", m.shoulder), m.arm = e.num("arm", m.arm), m.leg = e.num("leg", m.leg);
            r.test = e.flag("test");
            if (m.height < 50 || m.height > 250) continue;
            out.push_back(std::move(r));
        }
    return out;
}

}  // namespace

std::string sizesText()
{
    std::vector<std::filesystem::path> places;
    if (!fileOverride().empty()) places.push_back(fileOverride());
    else if (const char* s = std::getenv("DNURBS_SETTINGS_DIR"); s && *s)
        places.push_back(std::filesystem::path(s) / "garment" / "sizes.json");
    else if (const std::string h = supportFolder(); !h.empty())
        places.push_back(std::filesystem::path(h) / "Sophicfire" / "garment" / "sizes.json");
    for (const auto& p : places) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            std::string t = readFile(p);
            if (!t.empty()) return t;
        }
    }
    return kBuiltIn;
}

void setSizesFile(const std::string& path)
{
    std::lock_guard<std::mutex> lock(mutex());
    fileOverride() = path;
    loaded() = false;
}

const std::vector<SizeRow>& sizeTable()
{
    std::lock_guard<std::mutex> lock(mutex());
    if (!loaded()) {
        table() = parse(sizesText());
        if (table().empty()) table() = parse(kBuiltIn);
        loaded() = true;
    }
    return table();
}

const SizeRow* findSize(const std::string& system, const std::string& body, const std::string& size)
{
    const std::string sys = lower(system), b = parseBody(body), sz = lower(size);
    const auto& t = sizeTable();
    if (sz.empty() || sz == "test") {
        for (const SizeRow& r : t)
            if (r.body == b && r.test && lower(r.system) == sys) return &r;
        // A system without a test size: its middle size for the body.
        std::vector<const SizeRow*> in;
        for (const SizeRow& r : t)
            if (r.body == b && lower(r.system) == sys) in.push_back(&r);
        if (!in.empty()) return in[in.size() / 2];
        for (const SizeRow& r : t)
            if (r.body == b && r.test) return &r;
        return nullptr;
    }
    for (const SizeRow& r : t)
        if (r.body == b && lower(r.system) == sys && lower(r.size) == sz) return &r;
    return nullptr;
}

std::string sizeNames(const std::string& system, const std::string& body)
{
    std::string s;
    for (const SizeRow& r : sizeTable())
        if (lower(r.system) == lower(system) && r.body == parseBody(body)) s += (s.empty() ? "" : ", ") + r.size;
    return s;
}

std::optional<Pose> parsePose(const std::string& s)
{
    const std::string l = lower(s);
    if (l == "stand" || l == "standing" || l == "站") return Pose::Stand;
    if (l == "walk" || l == "walking" || l == "走") return Pose::Walk;
    if (l == "sit" || l == "sitting" || l == "坐") return Pose::Sit;
    if (l == "armsup" || l == "arms_up" || l == "raised" || l == "armsraised" || l == "抬手") return Pose::ArmsUp;
    return std::nullopt;
}

const char* poseName(Pose p)
{
    switch (p) {
    case Pose::Walk: return "Walk";
    case Pose::Sit: return "Sit";
    case Pose::ArmsUp: return "ArmsUp";
    default: return "Stand";
    }
}

std::string parseBody(const std::string& s)
{
    const std::string l = lower(s);
    if (l == "woman" || l == "women" || l == "female" || l == "f" || l == "女" || l == "女装") return "woman";
    if (l == "man" || l == "men" || l == "male" || l == "m" || l == "男" || l == "男装") return "man";
    if (l == "child" || l == "children" || l == "kid" || l == "kids" || l == "儿童" || l == "童装") return "child";
    return {};
}

MannequinSpec specOf(const SizeRow& r)
{
    MannequinSpec s;
    s.body = r.body, s.system = r.system, s.size = r.size, s.m = r.m;
    return s;
}

// ---- the body's shape ------------------------------------------------------------------------------------------------------

namespace {

constexpr int kTorsoAround = 24;
constexpr int kLimbAround = 12;

// The tape round a closed polygon: its convex hull's perimeter (in its xy plane after `toPlane`).
double hullPerimeter(std::vector<ON_2dPoint> p)
{
    if (p.size() < 3) return 0;
    std::sort(p.begin(), p.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    auto cross = [](const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    std::vector<ON_2dPoint> h(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], p[i - 1]) <= 0) --k;
        h[k++] = p[i - 1];
    }
    h.resize(k - 1);
    double L = 0;
    for (size_t i = 0; i < h.size(); ++i) L += h[i].DistanceTo(h[(i + 1) % h.size()]);
    return L;
}

// A torso cross-section: an ellipse `width` across (x) and `depth` deep (y), centred at y = yc, a bust's two forward lobes
// (`bump`, a share of the depth), at height z. Its points: n round it, starting at +x, counter-clockwise seen from above.
struct Ring {
    double z = 0, width = 0, depth = 0, bump = 0, yc = 0;
};
std::vector<ON_2dPoint> ringShape(const Ring& r, int n)
{
    std::vector<ON_2dPoint> out;
    const double a = r.width / 2, b = r.depth / 2;
    for (int i = 0; i < n; ++i) {
        const double t = 2 * ON_PI * i / n;
        double x = a * std::cos(t), y = b * std::sin(t);
        if (r.bump > 0 && y < 0) {
            // Two lobes either side of the centre front (front is -y): at 30 degrees off it, about 22 degrees wide.
            auto lobe = [&](double c) {
                double d = std::remainder(t - c, 2 * ON_PI);
                return std::exp(-(d * d) / (2 * 0.38 * 0.38));
            };
            const double front = -ON_PI / 2;
            y -= r.bump * r.depth * (lobe(front - 0.52) + lobe(front + 0.52));
        }
        out.emplace_back(x, y + r.yc);
    }
    return out;
}
// The ring's width and depth for a girth (the tape round it) at a depth-to-width ratio.
Ring ringFor(double z, double girth, double ratio, double bump, double yc)
{
    Ring r{z, 1, ratio, bump, 0};
    std::vector<ON_2dPoint> pts = ringShape(r, 96);
    const double L = hullPerimeter(pts);
    const double s = L > 0 ? girth / L : 1;
    r.width *= s, r.depth *= s, r.yc = yc;
    return r;
}

// A tube: rings of points (each `n` round), capped at both ends by a point.
struct Tube {
    std::vector<std::vector<ON_3dPoint>> rings;
    ON_3dPoint startCap, endCap;
};

void addTube(ON_Mesh& m, const Tube& t)
{
    if (t.rings.size() < 2) return;
    const int n = int(t.rings[0].size());
    const int base = m.m_V.Count();
    for (const auto& ring : t.rings)
        for (const ON_3dPoint& p : ring) m.m_V.Append(ON_3fPoint(p));
    const int s = m.m_V.Count();
    m.m_V.Append(ON_3fPoint(t.startCap));
    const int e = m.m_V.Count();
    m.m_V.Append(ON_3fPoint(t.endCap));
    auto at = [&](size_t r, int i) { return base + int(r) * n + ((i % n) + n) % n; };
    // Faces facing out: the rings run counter-clockwise seen from the end the tube runs to.
    for (size_t r = 0; r + 1 < t.rings.size(); ++r)
        for (int i = 0; i < n; ++i) {
            ON_MeshFace f;
            f.vi[0] = at(r, i), f.vi[1] = at(r, i + 1), f.vi[2] = at(r + 1, i + 1), f.vi[3] = at(r + 1, i);
            m.m_F.Append(f);
        }
    for (int i = 0; i < n; ++i) {
        ON_MeshFace f;
        f.vi[0] = s, f.vi[1] = at(0, i + 1), f.vi[2] = at(0, i), f.vi[3] = f.vi[2];
        m.m_F.Append(f);
        const size_t last = t.rings.size() - 1;
        f.vi[0] = e, f.vi[1] = at(last, i), f.vi[2] = at(last, i + 1), f.vi[3] = f.vi[2];
        m.m_F.Append(f);
    }
}

// A limb along joints: each joint with its ring's two radii (across `hint`, and across the other way). The rings stand
// square to the path, a bent joint's ring on the bisector (stretched so the limb keeps its thickness through the bend).
struct Joint {
    ON_3dPoint p;
    double ru = 1, rv = 1;  // radii along u (towards `hint`) and v
};
Tube limb(const std::vector<Joint>& js, const ON_3dVector& hint, int n, double capOut = 0.6)
{
    Tube t;
    const size_t k = js.size();
    for (size_t i = 0; i < k; ++i) {
        ON_3dVector tin = i > 0 ? js[i].p - js[i - 1].p : js[1].p - js[0].p;
        ON_3dVector tout = i + 1 < k ? js[i + 1].p - js[i].p : tin;
        tin.Unitize(), tout.Unitize();
        ON_3dVector tg = tin + tout;
        if (!tg.Unitize()) tg = tout;
        // The bend's stretch: across the bend the ring is 1/cos(half the turn) wider.
        const double c = std::clamp(tin * tout, -0.95, 1.0);
        const double halfCos = std::sqrt((1 + c) / 2);
        ON_3dVector bendDir = tout - tin;
        const bool bent = bendDir.Unitize() && halfCos < 0.999;
        ON_3dVector u = hint - tg * (hint * tg);
        if (!u.Unitize()) u.PerpendicularTo(tg), u.Unitize();
        const ON_3dVector v = ON_CrossProduct(tg, u);
        std::vector<ON_3dPoint> ring;
        for (int j = 0; j < n; ++j) {
            const double a = 2 * ON_PI * j / n;
            ON_3dVector d = u * (js[i].ru * std::cos(a)) + v * (js[i].rv * std::sin(a));
            if (bent) d = d + bendDir * ((d * bendDir) * (1 / halfCos - 1));
            ring.push_back(js[i].p + d);
        }
        t.rings.push_back(ring);
    }
    ON_3dVector t0 = js[1].p - js[0].p, t1 = js[k - 1].p - js[k - 2].p;
    t0.Unitize(), t1.Unitize();
    t.startCap = js[0].p - t0 * (capOut * std::min(js[0].ru, js[0].rv));
    t.endCap = js[k - 1].p + t1 * (capOut * std::min(js[k - 1].ru, js[k - 1].rv));
    // The rings must run counter-clockwise seen from where the tube runs to (faces out): u x v = tangent, so they do.
    return t;
}

// A point turned about an axis through `centre`.
ON_3dPoint turned(const ON_3dPoint& p, double angle, const ON_3dVector& axis, const ON_3dPoint& centre)
{
    ON_Xform r;
    r.Rotation(angle, axis, centre);
    return r * p;
}

double deg(double d) { return d * ON_PI / 180; }

// The body type's heights (shares of the stature) and shape ratios.
struct Type {
    double waistZ, bustZ, armpitZ, shoulderZ, neckZ, chinZ;
    double headW, headD;  // shares of the stature
    double hipR, waistR, bustR, bustBump, armpitR;
    double kneeZ;
};
Type typeOf(const std::string& body)
{
    if (body == "man") return {0.600, 0.720, 0.745, 0.818, 0.838, 0.870, 0.090, 0.112, 0.70, 0.78, 0.66, 0.0, 0.58, 0.285};
    if (body == "child") return {0.590, 0.690, 0.715, 0.780, 0.800, 0.830, 0.118, 0.140, 0.76, 0.86, 0.76, 0.0, 0.66, 0.280};
    return {0.615, 0.720, 0.742, 0.812, 0.832, 0.868, 0.094, 0.116, 0.72, 0.74, 0.70, 0.16, 0.60, 0.285};
}

struct Built {
    ON_Mesh cage;
    std::vector<Ring> torso;   // in body coordinates (before `at`), z from the floor
    double zShift = 0;         // the torso's z lowered by this (sitting)
    double zBust = 0, zWaist = 0, zHip = 0, zArmpit = 0, zShoulder = 0, zNeck = 0, zCrotch = 0;
    ON_3dPoint shoulderL, shoulderR, wristL, wristR;  // the shoulder points and wrists as posed
    ON_3dPoint ankleL, ankleR, crotch;
};

// The cage (the control net, its points on the surface wanted) for a spec, in cm, standing at the origin.
Built cage(const MannequinSpec& s, const BodyMeasures& m)
{
    Built b;
    const Type ty = typeOf(s.body);
    const double H = m.height, L = m.leg;
    const double zHip = L + 0.05 * H, zW = ty.waistZ * H, zB = ty.bustZ * H, zA = ty.armpitZ * H, zS = ty.shoulderZ * H, zN = ty.neckZ * H,
                 zC = ty.chinZ * H;
    const double headW = ty.headW * H, headD = ty.headD * H, headH = H - zC;
    // Girths and their rings, from the crotch up.
    const Ring hip = ringFor(zHip, m.hip, ty.hipR, 0, 0.02 * m.hip / ON_PI);
    const Ring bust = ringFor(zB, m.bust, ty.bustR, ty.bustBump, -0.005 * m.bust / ON_PI);
    const double chestDepth = bust.depth;
    std::vector<Ring> R;
    R.push_back(ringFor(L + 0.012 * H, 0.86 * m.hip, ty.hipR * 1.05, 0, hip.yc));
    R.push_back(ringFor(0.5 * (L + 0.012 * H + zHip), 0.96 * m.hip, ty.hipR, 0, hip.yc));
    R.push_back(hip);
    R.push_back(ringFor(0.5 * (zHip + zW), 0.5 * (m.hip + m.waist) - 0.01 * m.hip, 0.5 * (ty.hipR + ty.waistR), 0, 0.5 * hip.yc));
    R.push_back(ringFor(zW, m.waist, ty.waistR, 0, 0));
    const double under = s.body == "woman" ? m.waist + 0.45 * (m.bust - m.waist) : m.waist + 0.75 * (m.bust - m.waist);
    R.push_back(ringFor(zW + 0.55 * (zB - zW), under, 0.5 * (ty.waistR + ty.bustR), ty.bustBump * 0.35, bust.yc));
    R.push_back(bust);
    R.push_back(ringFor(zA, 0.98 * m.bust, ty.armpitR, ty.bustBump * 0.2, bust.yc));
    // The shoulders: as wide as the shoulder points less the arm at its top, sloping to the neck.
    const double armTopR = 0.34 * m.bust / (2 * ON_PI);
    const double neckG = (s.body == "child" ? 0.43 : 0.40) * m.bust;
    const double neckW = neckG / ON_PI;
    R.push_back({zS - 0.03 * H, m.shoulder - 1.1 * armTopR, 0.62 * chestDepth, 0, bust.yc + 0.04 * chestDepth});
    R.push_back({zS - 0.004 * H, m.shoulder - 1.6 * armTopR, 0.48 * chestDepth, 0, bust.yc + 0.10 * chestDepth});
    R.push_back({0.5 * (zS + zN), neckW + 0.45 * (m.shoulder - neckW), 0.36 * chestDepth, 0, bust.yc + 0.14 * chestDepth});
    R.push_back({zN, neckW * 1.15, neckW * 1.0, 0, bust.yc + 0.14 * chestDepth});
    R.push_back({zC - 0.012 * H, neckW * 0.95, neckW * 0.95, 0, bust.yc + 0.10 * chestDepth});
    // The head.
    const double hy = bust.yc + 0.02 * headD;
    R.push_back({zC + 0.08 * headH, 0.80 * headW, 0.80 * headD, 0, hy - 0.06 * headD});
    R.push_back({zC + 0.40 * headH, 0.98 * headW, 0.98 * headD, 0, hy});
    R.push_back({zC + 0.70 * headH, 0.94 * headW, 0.96 * headD, 0, hy + 0.02 * headD});
    R.push_back({zC + 0.92 * headH, 0.62 * headW, 0.66 * headD, 0, hy + 0.03 * headD});
    b.torso = R;
    b.zBust = zB, b.zWaist = zW, b.zHip = zHip, b.zArmpit = zA, b.zShoulder = zS, b.zNeck = zN, b.zCrotch = L;

    // The pose: the legs and how low the torso sits.
    const double thighR = 0.58 * m.hip / (2 * ON_PI), kneeR = 0.38 * m.hip / (2 * ON_PI), calfR = 0.39 * m.hip / (2 * ON_PI),
                 ankleR = 0.23 * m.hip / (2 * ON_PI);
    const double hipJointX = std::max(hip.width / 2 - 0.95 * thighR, 0.6 * thighR);
    const double zKnee = ty.kneeZ * H, zAnkle = 0.045 * H;
    const double thighLen = zHip - zKnee, shinLen = zKnee - zAnkle;
    double zShift = 0;
    auto legJoints = [&](double side, double hipFlex, double kneeFlex) {
        // Hip joint, knee, mid-shin, ankle, turned forward (to -y) by the hip's and the knee's flexion.
        const ON_3dPoint hipJ(side * hipJointX, hip.yc, zHip);
        const ON_3dVector down(0, 0, -1);
        ON_3dVector thighDir = down;
        thighDir = turned(ON_3dPoint::Origin + thighDir, -hipFlex, ON_3dVector::XAxis, ON_3dPoint::Origin) - ON_3dPoint::Origin;
        const ON_3dPoint knee = hipJ + thighDir * thighLen + ON_3dVector(-side * 0.06 * hipJointX, 0, 0);
        ON_3dVector shinDir = turned(ON_3dPoint::Origin + thighDir, kneeFlex, ON_3dVector::XAxis, ON_3dPoint::Origin) - ON_3dPoint::Origin;
        const ON_3dPoint ankle = knee + shinDir * shinLen;
        std::vector<Joint> j;
        j.push_back({hipJ + ON_3dVector(0, 0, 0.03 * H), thighR * 0.92, thighR * 0.92});
        j.push_back({hipJ + thighDir * (0.08 * thighLen), thighR, thighR});
        j.push_back({hipJ + thighDir * (0.5 * thighLen), 0.5 * (thighR + kneeR) * 1.04, 0.5 * (thighR + kneeR) * 1.04});
        j.push_back({knee, kneeR, kneeR});
        j.push_back({knee + (ankle - knee) * 0.3, calfR, calfR});
        j.push_back({knee + (ankle - knee) * 0.75, 0.5 * (calfR + ankleR), 0.5 * (calfR + ankleR)});
        j.push_back({ankle, ankleR, ankleR});
        return j;
    };
    double flexL = 0, flexR = 0, kneeL = 0, kneeR2 = 0;
    switch (s.pose) {
    case Pose::Walk: flexL = deg(-14), kneeL = deg(18), flexR = deg(20), kneeR2 = deg(4); break;
    case Pose::Sit: flexL = flexR = deg(90), kneeL = kneeR2 = deg(90); break;
    default: break;
    }
    std::vector<Joint> legL = legJoints(1, flexL, kneeL), legR = legJoints(-1, flexR, kneeR2);
    if (s.pose == Pose::Sit) {
        // The feet on the floor: everything above them lowered.
        zShift = std::max(0.0, std::min(legL.back().p.z, legR.back().p.z) - zAnkle);
    } else if (s.pose == Pose::Walk) {
        zShift = std::max(0.0, std::min(legL.back().p.z, legR.back().p.z) - zAnkle);
    }
    const ON_3dVector down(0, 0, -zShift);
    for (Joint& j : legL) j.p = j.p + down;
    for (Joint& j : legR) j.p = j.p + down;
    b.zShift = zShift;

    // The arms: from inside the shoulder to the wrist and the hand.
    // The arm is measured from the shoulder point (the top of the arm), its joint a little in and down: the bones made long
    // enough that the shoulder point to the wrist is the arm asked for (along a straight arm).
    const double handLen = 0.108 * H;
    auto armBones = [&](const ON_3dPoint& joint, const ON_3dPoint& point, const ON_3dVector& dir) {
        const ON_3dVector d = joint - point;
        const double b = d * dir, c = d * d - m.arm * m.arm;
        return std::max(0.5 * m.arm, -b + std::sqrt(std::max(0.0, b * b - c)));
    };
    double upperLen = 0.56 * m.arm, foreLen = 0.44 * m.arm;
    const double elbowR = 0.27 * m.bust / (2 * ON_PI), foreR = 0.28 * m.bust / (2 * ON_PI), wristR = 0.175 * m.bust / (2 * ON_PI);
    auto armJoints = [&](double side, double abduct, double flex, double elbowFlex) {
        const ON_3dPoint shoulderJ(side * (m.shoulder / 2 - armTopR), bust.yc + 0.05 * chestDepth, zS - 0.9 * armTopR - zShift);
        ON_3dVector dir(0, 0, -1);
        dir = turned(ON_3dPoint::Origin + dir, -side * abduct, ON_3dVector::YAxis, ON_3dPoint::Origin) - ON_3dPoint::Origin;
        dir = turned(ON_3dPoint::Origin + dir, -flex, ON_3dVector::XAxis, ON_3dPoint::Origin) - ON_3dPoint::Origin;
        const double bones = armBones(shoulderJ, ON_3dPoint(side * m.shoulder / 2, bust.yc + 0.05 * chestDepth, zS - zShift), dir);
        upperLen = 0.56 * bones, foreLen = 0.44 * bones;
        const ON_3dPoint elbow = shoulderJ + dir * upperLen;
        ON_3dVector fdir = turned(ON_3dPoint::Origin + dir, -elbowFlex, ON_3dVector::XAxis, ON_3dPoint::Origin) - ON_3dPoint::Origin;
        const ON_3dPoint wrist = elbow + fdir * foreLen;
        std::vector<Joint> j;
        j.push_back({shoulderJ - dir * (0.6 * armTopR), armTopR * 0.95, armTopR * 0.95});
        j.push_back({shoulderJ + dir * (0.35 * upperLen), armTopR, armTopR * 0.95});
        j.push_back({elbow, elbowR, elbowR});
        j.push_back({elbow + fdir * (0.35 * foreLen), foreR, foreR * 0.9});
        j.push_back({wrist, wristR * 1.2, wristR * 0.8});
        j.push_back({wrist + fdir * (0.45 * handLen), 0.027 * H, 0.012 * H});
        j.push_back({wrist + fdir * (0.85 * handLen), 0.021 * H, 0.009 * H});
        return j;
    };
    double abd = deg(24), flexA = 0, flexB = 0, elbow = deg(6);  // an A stance: garments go on past the arms
    std::vector<Joint> armL, armR;
    switch (s.pose) {
    case Pose::Walk: armL = armJoints(1, abd, deg(18), deg(14)), armR = armJoints(-1, abd, deg(-16), deg(4)); break;
    case Pose::Sit: armL = armJoints(1, deg(8), deg(28), deg(40)), armR = armJoints(-1, deg(8), deg(28), deg(40)); break;
    case Pose::ArmsUp: armL = armJoints(1, deg(150), 0, deg(0)), armR = armJoints(-1, deg(150), 0, deg(0)); break;
    default: armL = armJoints(1, abd, flexA, elbow), armR = armJoints(-1, abd, flexB, elbow); break;
    }
    // The palm faces the body: the hand's flat across the arm's front-back (y) when hanging, the arm's x when raised.
    const ON_3dVector handHint = s.pose == Pose::ArmsUp ? ON_3dVector::XAxis : ON_3dVector::YAxis;

    // The torso tube (lowered when sitting).
    Tube torso;
    for (const Ring& r : R) {
        std::vector<ON_3dPoint> ring;
        for (const ON_2dPoint& q : ringShape(r, kTorsoAround)) ring.emplace_back(q.x, q.y, r.z - zShift);
        torso.rings.push_back(ring);
    }
    torso.startCap = ON_3dPoint(0, R.front().yc, L - 0.004 * H - zShift);
    torso.endCap = ON_3dPoint(0, R.back().yc, H - zShift);
    addTube(b.cage, torso);
    addTube(b.cage, limb(legL, ON_3dVector::YAxis, kLimbAround));
    addTube(b.cage, limb(legR, ON_3dVector::YAxis, kLimbAround));
    addTube(b.cage, limb(armL, handHint, kLimbAround));
    addTube(b.cage, limb(armR, handHint, kLimbAround));
    // The feet: closed forms from the heel to the toes, under each ankle.
    for (const auto* leg : {&legL, &legR}) {
        const ON_3dPoint a = leg->back().p;
        const double fl = 0.152 * H, fw = 0.038 * H;
        std::vector<Joint> f;
        const double zf = std::max(0.0, a.z - zAnkle);
        f.push_back({ON_3dPoint(a.x, a.y + 0.22 * fl, zf + 0.022 * H), 0.55 * fw, 0.020 * H});
        f.push_back({ON_3dPoint(a.x, a.y + 0.02 * fl, zf + 0.026 * H), 0.85 * fw, 0.026 * H});
        f.push_back({ON_3dPoint(a.x, a.y - 0.30 * fl, zf + 0.020 * H), fw, 0.020 * H});
        f.push_back({ON_3dPoint(a.x, a.y - 0.62 * fl, zf + 0.012 * H), 1.05 * fw, 0.012 * H});
        // Hint up: the foot's flat across (x) and its height (z).
        addTube(b.cage, limb(f, ON_3dVector::XAxis, 10, 0.4));
    }
    b.cage.ComputeFaceNormals();
    b.shoulderL = ON_3dPoint(m.shoulder / 2, bust.yc + 0.05 * chestDepth, zS - zShift);
    b.shoulderR = ON_3dPoint(-m.shoulder / 2, bust.yc + 0.05 * chestDepth, zS - zShift);
    b.wristL = armL[4].p, b.wristR = armR[4].p;
    b.ankleL = legL.back().p, b.ankleR = legR.back().p;
    b.crotch = ON_3dPoint(0, hip.yc, L - zShift);
    return b;
}

// The control points moved so the smooth surface passes through the cage's points (a few rounds of "move each by what
// its limit point misses").
void fitThrough(ON_SubD& s, int rounds)
{
    std::vector<const ON_SubDVertex*> vs;
    ON_SubDVertexIterator vit(s);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) vs.push_back(v);
    std::vector<ON_3dPoint> target;
    for (const ON_SubDVertex* v : vs) target.push_back(v->ControlNetPoint());
    for (int r = 0; r < rounds; ++r) {
        std::vector<ON_3dPoint> next;
        double worst = 0;
        for (size_t i = 0; i < vs.size(); ++i) {
            const ON_3dVector d = target[i] - vs[i]->SurfacePoint();
            worst = std::max(worst, d.Length());
            next.push_back(vs[i]->ControlNetPoint() + d * 0.9);
        }
        for (size_t i = 0; i < vs.size(); ++i) const_cast<ON_SubDVertex*>(vs[i])->SetControlNetPoint(next[i], true);
        s.ClearEvaluationCache();
        if (worst < 1e-4) break;
    }
}

// The mesh's separate parts (points joined by place), largest first.
std::vector<ON_Mesh> partsOf(const ON_Mesh& m)
{
    const int nv = m.m_V.Count();
    std::map<std::array<long long, 3>, int> where;
    std::vector<int> id(static_cast<size_t>(nv));
    for (int i = 0; i < nv; ++i) {
        const ON_3dPoint p = m.Vertex(i);
        id[size_t(i)] = where.emplace(std::array<long long, 3>{std::llround(p.x * 1e6), std::llround(p.y * 1e6), std::llround(p.z * 1e6)}, int(where.size()))
                            .first->second;
    }
    std::vector<int> up(where.size());
    for (size_t i = 0; i < up.size(); ++i) up[i] = int(i);
    auto root = [&](int x) {
        while (up[size_t(x)] != x) x = up[size_t(x)] = up[size_t(up[size_t(x)])];
        return x;
    };
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& face = m.m_F[f];
        for (int k = 1; k < 4; ++k) up[size_t(root(id[size_t(face.vi[k])]))] = root(id[size_t(face.vi[0])]);
    }
    std::map<int, std::vector<int>> faces;
    for (int f = 0; f < m.m_F.Count(); ++f) faces[root(id[size_t(m.m_F[f].vi[0])])].push_back(f);
    std::vector<ON_Mesh> out;
    for (const auto& [r, fs] : faces) {
        ON_Mesh p;
        std::map<int, int> vmap;
        for (int f : fs) {
            ON_MeshFace nf = m.m_F[f];
            for (int k = 0; k < 4; ++k) {
                auto [it, fresh] = vmap.emplace(nf.vi[k], p.m_V.Count());
                if (fresh) p.m_V.Append(m.m_V[nf.vi[k]]);
                nf.vi[k] = it->second;
            }
            p.m_F.Append(nf);
        }
        out.push_back(std::move(p));
    }
    std::sort(out.begin(), out.end(), [](const ON_Mesh& a, const ON_Mesh& b) { return a.m_F.Count() > b.m_F.Count(); });
    return out;
}

// The closed loops where a mesh crosses the plane z = h, as point lists.
std::vector<std::vector<ON_3dPoint>> sectionLoops(const ON_Mesh& m, double h)
{
    // Each crossing point keyed by its mesh edge; segments joined end to end.
    std::map<std::pair<int, int>, int> pointOf;
    std::vector<ON_3dPoint> pts;
    std::vector<std::pair<int, int>> segs;
    auto cross = [&](int a, int b) -> int {
        const std::pair<int, int> k = a < b ? std::make_pair(a, b) : std::make_pair(b, a);
        auto it = pointOf.find(k);
        if (it != pointOf.end()) return it->second;
        const ON_3dPoint pa = m.Vertex(a), pb = m.Vertex(b);
        const double t = (h - pa.z) / (pb.z - pa.z);
        pts.push_back(pa + (pb - pa) * t);
        pointOf[k] = int(pts.size()) - 1;
        return int(pts.size()) - 1;
    };
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& face = m.m_F[f];
        const int n = face.IsQuad() ? 4 : 3;
        std::vector<int> hit;
        for (int k = 0; k < n; ++k) {
            const int a = face.vi[k], b = face.vi[(k + 1) % n];
            const double za = m.Vertex(a).z - h, zb = m.Vertex(b).z - h;
            if ((za < 0) != (zb < 0)) hit.push_back(cross(a, b));
        }
        if (hit.size() == 2) segs.push_back({hit[0], hit[1]});
        else if (hit.size() == 4) segs.push_back({hit[0], hit[1]}), segs.push_back({hit[2], hit[3]});
    }
    std::map<int, std::vector<int>> adj;
    for (size_t i = 0; i < segs.size(); ++i) adj[segs[i].first].push_back(int(i)), adj[segs[i].second].push_back(int(i));
    std::vector<char> used(segs.size(), 0);
    std::vector<std::vector<ON_3dPoint>> loops;
    for (size_t s0 = 0; s0 < segs.size(); ++s0) {
        if (used[s0]) continue;
        std::vector<ON_3dPoint> loop;
        int cur = segs[s0].first, seg = int(s0);
        const int first = cur;
        while (seg >= 0 && !used[size_t(seg)]) {
            used[size_t(seg)] = 1;
            loop.push_back(pts[size_t(cur)]);
            cur = segs[size_t(seg)].first == cur ? segs[size_t(seg)].second : segs[size_t(seg)].first;
            int nextSeg = -1;
            for (int c : adj[cur])
                if (!used[size_t(c)]) nextSeg = c;
            seg = nextSeg;
            if (cur == first) break;
        }
        if (loop.size() >= 3) loops.push_back(std::move(loop));
    }
    return loops;
}

bool inside2d(const std::vector<ON_3dPoint>& l, double x, double y)
{
    bool in = false;
    for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++)
        if ((l[i].y > y) != (l[j].y > y) && x < (l[j].x - l[i].x) * (y - l[i].y) / (l[j].y - l[i].y) + l[i].x) in = !in;
    return in;
}

// The torso's loop at height h (the one round the point (0, yc)), else the largest.
std::vector<ON_3dPoint> torsoLoop(const ON_Mesh& torso, double h, double yc)
{
    auto loops = sectionLoops(torso, h);
    for (auto& l : loops)
        if (inside2d(l, 0, yc)) return l;
    std::vector<ON_3dPoint> best;
    for (auto& l : loops)
        if (l.size() > best.size()) best = l;
    return best;
}

double tape(const std::vector<ON_3dPoint>& loop)
{
    std::vector<ON_2dPoint> p;
    for (const ON_3dPoint& q : loop) p.emplace_back(q.x, q.y);
    return hullPerimeter(p);
}

// Where the loop crosses x = 0 on its front (least y) or back (most y) side.
std::optional<ON_3dPoint> crossX0(const std::vector<ON_3dPoint>& l, bool front)
{
    std::optional<ON_3dPoint> best;
    for (size_t i = 0; i < l.size(); ++i) {
        const ON_3dPoint a = l[i], b = l[(i + 1) % l.size()];
        if ((a.x < 0) == (b.x < 0)) continue;
        const double t = a.x / (a.x - b.x);
        const ON_3dPoint p = a + (b - a) * t;
        if (!best || (front ? p.y < best->y : p.y > best->y)) best = p;
    }
    return best;
}

std::optional<ON_3dPoint> extremeX(const std::vector<ON_3dPoint>& l, bool left)
{
    std::optional<ON_3dPoint> best;
    for (const ON_3dPoint& p : l)
        if (!best || (left ? p.x > best->x : p.x < best->x)) best = p;
    return best;
}

double polyLength(const std::vector<ON_3dPoint>& p, bool closed)
{
    double L = 0;
    for (size_t i = 0; i + 1 < p.size(); ++i) L += p[i].DistanceTo(p[i + 1]);
    if (closed && p.size() > 2) L += p.back().DistanceTo(p.front());
    return L;
}

}  // namespace

Mannequin buildMannequin(const MannequinSpec& spec)
{
    Mannequin out;
    const std::string body = parseBody(spec.body);
    if (body.empty()) {
        out.why = "Body is Woman, Man or Child.";
        return out;
    }
    MannequinSpec s = spec;
    s.body = body;
    const BodyMeasures& m = s.m;
    auto bad = [](double v, double lo, double hi) { return !(v >= lo && v <= hi); };
    if (bad(m.height, 60, 230) || bad(m.bust, 35, 180) || bad(m.waist, 30, 180) || bad(m.hip, 35, 190) || bad(m.shoulder, 15, 70) ||
        bad(m.arm, 20, 90) || bad(m.leg, 0.3 * m.height, 0.56 * m.height)) {
        out.why = "The measures are out of a body's range (cm: height 60-230, bust 35-180, waist 30-180, hip 35-190, shoulder 15-70, arm "
                  "20-90, leg 0.30-0.56 of the height).";
        return out;
    }
    // Built in cm; a second pass when the made girths miss the asked ones by more than half a percent.
    BodyMeasures asked = m;
    Built b;
    std::unique_ptr<ON_SubD> sd;
    ON_Mesh surface;
    std::vector<ON_Mesh> parts;
    for (int pass = 0; pass < 2; ++pass) {
        b = cage(s, asked);
        std::string why;
        sd = subdFromMesh(b.cage, false, &why);
        if (!sd) {
            out.why = "The body's SubD could not be made: " + why;
            return out;
        }
        fitThrough(*sd, 24);
        surface = subdSurfaceMesh(*sd, 3);
        parts = partsOf(surface);
        if (parts.empty()) {
            out.why = "The body has no surface.";
            return out;
        }
        const ON_Mesh& torso = parts.front();
        const double yc = b.torso[2].yc;
        const double gb = tape(torsoLoop(torso, b.zBust - b.zShift, yc)), gw = tape(torsoLoop(torso, b.zWaist - b.zShift, yc)),
                     gh = tape(torsoLoop(torso, b.zHip - b.zShift, yc));
        if (pass == 1 || (std::fabs(gb / m.bust - 1) < 0.005 && std::fabs(gw / m.waist - 1) < 0.005 && std::fabs(gh / m.hip - 1) < 0.005)) break;
        if (gb > 0) asked.bust *= m.bust / gb;
        if (gw > 0) asked.waist *= m.waist / gw;
        if (gh > 0) asked.hip *= m.hip / gh;
    }
    // The lines, in cm on the made surface.
    const ON_Mesh& torso = parts.front();
    const double yc = b.torso[2].yc;
    const double zs = b.zShift;
    auto ringLine = [&](const char* id, const char* label, double z) {
        MannequinLine l;
        l.id = id, l.label = label, l.closed = true;
        l.points = torsoLoop(torso, z - zs, yc);
        l.length = tape(l.points);
        out.lines.push_back(l);
    };
    ringLine("bust", "胸围线", b.zBust);
    ringLine("waist", "腰围线", b.zWaist);
    ringLine("hip", "臀围线", b.zHip);
    // The shoulder lines: side neck point to shoulder point, on the surface (snapped to the nearest of every part).
    const double H = m.height;
    ON_Mesh all;
    for (const ON_Mesh& p : parts) all.Append(p);
    ph::BodyPtr touch = clothMeshBody(all, 0.15 * H);
    auto snap = [&](const ON_3dPoint& p) {
        ON_3dPoint c;
        ON_3dVector n;
        if (touch && touch->distance(p, c, n) < 1e299) return c;
        return p;
    };
    const auto neckLoop = torsoLoop(torso, b.zNeck - zs, yc);
    for (int side : {1, -1}) {
        MannequinLine l;
        l.id = side > 0 ? "shoulder_left" : "shoulder_right";
        l.label = side > 0 ? "左肩线" : "右肩线";
        const auto np = extremeX(neckLoop, side > 0);
        const ON_3dPoint from = np ? *np : ON_3dPoint(side * 0.05 * H, yc, b.zNeck - zs);
        const ON_3dPoint to = side > 0 ? b.shoulderL : b.shoulderR;
        for (int i = 0; i <= 12; ++i) {
            const double t = i / 12.0;
            ON_3dPoint p = from + (to - from) * t;
            p.z += 0.03 * H * std::sin(ON_PI * t) + 0.01 * H;  // from above, so it lands on the top of the shoulder
            l.points.push_back(snap(p));
        }
        l.length = polyLength(l.points, false);
        out.lines.push_back(l);
    }
    // The side seams (armpit to hip), the centre front and back (neck to crotch), from torso sections.
    const double zTop = b.zArmpit - 0.02 * H, zLow = b.zHip;
    for (int side : {1, -1}) {
        MannequinLine l;
        l.id = side > 0 ? "side_left" : "side_right";
        l.label = side > 0 ? "左侧缝线" : "右侧缝线";
        for (int i = 0; i <= 16; ++i) {
            const double z = zTop + (zLow - zTop) * i / 16.0;
            if (auto p = extremeX(torsoLoop(torso, z - zs, yc), side > 0)) l.points.push_back(*p);
        }
        l.length = polyLength(l.points, false);
        out.lines.push_back(l);
    }
    for (bool front : {true, false}) {
        MannequinLine l;
        l.id = front ? "centre_front" : "centre_back";
        l.label = front ? "前中心线" : "后中心线";
        const double z0 = b.zNeck - 0.01 * H, z1 = b.zCrotch + 0.03 * H;
        for (int i = 0; i <= 24; ++i) {
            const double z = z0 + (z1 - z0) * i / 24.0;
            if (auto p = crossX0(torsoLoop(torso, z - zs, yc), front)) l.points.push_back(*p);
        }
        l.length = polyLength(l.points, false);
        out.lines.push_back(l);
    }
    // Measured back (cm).
    ON_BoundingBox box;
    for (int i = 0; i < surface.m_V.Count(); ++i) box.Set(surface.Vertex(i), box.IsValid());
    out.measured.height = box.m_max.z - box.m_min.z;
    if (const MannequinLine* l = lineOf(out, "bust")) out.measured.bust = l->length;
    if (const MannequinLine* l = lineOf(out, "waist")) out.measured.waist = l->length;
    if (const MannequinLine* l = lineOf(out, "hip")) out.measured.hip = l->length;
    out.measured.shoulder = b.shoulderL.DistanceTo(b.shoulderR);
    out.measured.arm = (b.shoulderL.DistanceTo(b.wristL) + b.shoulderR.DistanceTo(b.wristR)) / 2;
    out.measured.leg = s.pose == Pose::Stand ? b.crotch.z : m.leg;
    // To the model: cm to its units, standing at `at`.
    ON_Xform x = ON_Xform::DiagonalTransformation(spec.unitsPerCm);
    x = ON_Xform::TranslationTransformation(ON_3dVector(spec.at)) * x;
    sd->Transform(x);
    for (MannequinLine& l : out.lines) {
        for (ON_3dPoint& p : l.points) p = x * p;
        l.length *= spec.unitsPerCm;
    }
    out.controlPoints = int(sd->VertexCount());
    out.parts = int(parts.size());
    out.body = std::shared_ptr<ON_SubD>(sd.release());
    out.ok = true;
    return out;
}

const MannequinLine* lineOf(const Mannequin& m, const std::string& id)
{
    for (const MannequinLine& l : m.lines)
        if (l.id == id) return &l;
    return nullptr;
}

// ---- in the document ---------------------------------------------------------------------------------------------------------

std::string specJson(const MannequinSpec& s)
{
    Info i = Info::mapOf();
    i.set("body", Info::of(s.body));
    i.set("system", Info::of(s.system));
    i.set("size", Info::of(s.size));
    i.set("pose", Info::of(poseName(s.pose)));
    Info m = Info::mapOf();
    m.set("height", Info::of(s.m.height)), m.set("bust", Info::of(s.m.bust)), m.set("waist", Info::of(s.m.waist)), m.set("hip", Info::of(s.m.hip));
    m.set("shoulder", Info::of(s.m.shoulder)), m.set("arm", Info::of(s.m.arm)), m.set("leg", Info::of(s.m.leg));
    i.set("measures_cm", m);
    i.set("at", Info::of(s.at));
    i.set("units_per_cm", Info::of(s.unitsPerCm));
    return i.json();
}

std::optional<MannequinSpec> specFromJson(const std::string& text)
{
    const auto v = json::parse(text);
    if (!v || !v->isObject()) return std::nullopt;
    MannequinSpec s;
    s.body = v->str("body", s.body), s.system = v->str("system", s.system), s.size = v->str("size");
    if (auto p = parsePose(v->str("pose", "Stand"))) s.pose = *p;
    if (const json::Value* m = v->get("measures_cm")) {
        s.m.height = m->num("height", s.m.height), s.m.bust = m->num("bust", s.m.bust), s.m.waist = m->num("waist", s.m.waist);
        s.m.hip = m->num("hip", s.m.hip), s.m.shoulder = m->num("shoulder", s.m.shoulder), s.m.arm = m->num("arm", s.m.arm);
        s.m.leg = m->num("leg", s.m.leg);
    }
    if (const json::Value* a = v->get("at"); a && a->items.size() == 3)
        s.at = ON_3dPoint(a->items[0].n, a->items[1].n, a->items[2].n);
    s.unitsPerCm = v->num("units_per_cm", s.unitsPerCm);
    return s;
}

std::optional<MannequinSpec> mannequinOf(const Object& o)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == kMannequinKey) return specFromJson(v);
    return std::nullopt;
}

std::optional<MannequinMade> addMannequin(Document& doc, const MannequinSpec& s, std::string* why)
{
    MannequinMade made;
    made.m = buildMannequin(s);
    if (!made.m.ok) {
        if (why) *why = made.m.why;
        return std::nullopt;
    }
    int layer = -1;
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].name == kMannequinLayer && doc.layers()[i].parent < 0) layer = int(i);
    if (layer < 0) {
        Layer l;
        l.name = kMannequinLayer;
        l.color = ON_Color(205, 190, 172);
        layer = doc.addLayer(l);
    }
    // A free name: mannequin, mannequin2 ...
    std::string name = "mannequin";
    for (int k = 2;; ++k) {
        bool taken = false;
        for (const Object& o : doc.objects()) taken = taken || o.name == name;
        if (!taken) break;
        name = "mannequin" + std::to_string(k);
    }
    made.name = name;
    made.body = doc.add(*made.m.body, layer);
    if (!made.body) {
        if (why) *why = "The body could not be added to the model.";
        return std::nullopt;
    }
    doc.setObjectName(made.body, name);
    doc.setObjectUserStrings(made.body, {{kMannequinKey, specJson(s)}});
    char u[37];
    const std::string bodyId = ON_UuidToString(doc.find(made.body)->uuid, u);
    for (const MannequinLine& l : made.m.lines) {
        if (l.points.size() < 2) continue;
        ON_Polyline pl;
        for (const ON_3dPoint& p : l.points) pl.Append(p);
        if (l.closed) pl.Append(l.points.front());
        ON_PolylineCurve c(pl);
        const ObjectId id = doc.add(c, layer);
        if (!id) continue;
        doc.setObjectName(id, name + "." + l.id);
        doc.setObjectUserStrings(id, {{kMannequinLineKey, l.id}, {kMannequinOfKey, bodyId}});
        doc.setObjectColor(id, l.closed ? ON_Color(200, 60, 60) : ON_Color(60, 90, 200));
        made.lines.push_back(id);
    }
    return made;
}

std::string measuresLine(const MannequinSpec& s, const Mannequin& m)
{
    char b[512];
    std::snprintf(b, sizeof b,
                  "%s %s%s%s, %s: height %.1f cm, bust %.1f (asked %.1f), waist %.1f (%.1f), hip %.1f (%.1f), shoulder %.1f, arm %.1f, leg %.1f; "
                  "%d control points, %zu lines",
                  s.body.c_str(), s.system.c_str(), s.size.empty() ? "" : " ", s.size.c_str(), poseName(s.pose), m.measured.height, m.measured.bust,
                  s.m.bust, m.measured.waist, s.m.waist, m.measured.hip, s.m.hip, m.measured.shoulder, m.measured.arm, s.m.leg, m.controlPoints,
                  m.lines.size());
    return b;
}

Info mannequinInfo(const MannequinSpec& s, const Mannequin& m)
{
    Info i = Info::mapOf();
    i.set("body", Info::of(s.body)), i.set("system", Info::of(s.system)), i.set("size", Info::of(s.size)), i.set("pose", Info::of(poseName(s.pose)));
    Info asked = Info::mapOf(), got = Info::mapOf();
    asked.set("height", Info::of(s.m.height)), asked.set("bust", Info::of(s.m.bust)), asked.set("waist", Info::of(s.m.waist));
    asked.set("hip", Info::of(s.m.hip)), asked.set("shoulder", Info::of(s.m.shoulder)), asked.set("arm", Info::of(s.m.arm)), asked.set("leg", Info::of(s.m.leg));
    got.set("height", Info::of(m.measured.height)), got.set("bust", Info::of(m.measured.bust)), got.set("waist", Info::of(m.measured.waist));
    got.set("hip", Info::of(m.measured.hip)), got.set("shoulder", Info::of(m.measured.shoulder)), got.set("arm", Info::of(m.measured.arm));
    i.set("measures_cm", asked), i.set("measured_cm", got);
    std::vector<Info> lines;
    for (const MannequinLine& l : m.lines) lines.push_back(Info::of(l.id));
    i.set("lines", Info::listOf(lines));
    i.set("control_points", Info::of(m.controlPoints));
    return i;
}

}  // namespace dn::garment
