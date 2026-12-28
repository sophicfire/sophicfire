// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52C: the members as solids, the report, the JSON and the comparison table of StructureLayout. See
// StructureLayout.h. Our own code and words.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/StructureLayout.h"
#include "core/StructureQuick.h"

namespace dn::structure {

namespace {

std::string fmt(const char* f, double v)
{
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}
std::string metres(double m) { return fmt(std::fabs(m) < 10 ? "%.1f m" : "%.0f m", m); }
std::string thousands(double v)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.0f", v);
    std::string s = b, out;
    const size_t n = s.size();
    for (size_t i = 0; i < n; ++i) {
        out += s[i];
        if (s[0] != '-' && (n - 1 - i) % 3 == 0 && i + 1 < n) out += ',';
    }
    return out;
}

// A profile in the section's own frame: x across (width), y along the depth.
std::vector<ON_2dPoint> profile(const Section* s, double depth, double width)
{
    const double h = depth / 2, w = width / 2;
    const std::string shape = s ? s->shape : "box";
    std::vector<ON_2dPoint> p;
    if (shape == "round") {
        for (int i = 0; i < 8; ++i) p.push_back(ON_2dPoint(w * std::cos(i * ON_PI / 4), h * std::sin(i * ON_PI / 4)));
    } else if (shape == "i") {
        const double tf = std::max(depth * 0.09, 1e-9), tw = std::max(width * 0.14, 1e-9);
        const double xy[12][2] = {{-w, -h}, {w, -h}, {w, -h + tf}, {tw / 2, -h + tf}, {tw / 2, h - tf}, {w, h - tf},
                                  {w, h},   {-w, h}, {-w, h - tf}, {-tw / 2, h - tf}, {-tw / 2, -h + tf}, {-w, -h + tf}};
        for (const auto& q : xy) p.push_back(ON_2dPoint(q[0], q[1]));
    } else if (shape == "plate") {
        // Hangs from the line: its top edge on it.
        const double xy[4][2] = {{-w, -depth}, {w, -depth}, {w, 0}, {-w, 0}};
        for (const auto& q : xy) p.push_back(ON_2dPoint(q[0], q[1]));
    } else {
        const double xy[4][2] = {{-w, -h}, {w, -h}, {w, h}, {-w, h}};
        for (const auto& q : xy) p.push_back(ON_2dPoint(q[0], q[1]));
    }
    return p;
}

}  // namespace

ON_Mesh memberMesh(const std::vector<Member>& members, const std::vector<Role>& roles)
{
    ON_Mesh m;
    for (const Member& mb : members) {
        if (!roles.empty() && std::find(roles.begin(), roles.end(), mb.role) == roles.end()) continue;
        const Section* s = sectionNamed(mb.section);
        if (s && s->shape == "line") continue;
        if (mb.line.Count() < 2 || !(mb.depth > 0)) continue;
        // A solid needs no more points than the eye does: points closer than a few depths (or a fortieth of the line) to
        // the last one kept are left out, unless the line turns there. Keeps a lath grid shell light.
        ON_Polyline line;
        std::vector<ON_3dVector> ups;
        {
            const double minStep = std::max(3 * std::max(mb.depth, mb.width), mb.line.Length() / 40);
            for (int i = 0; i < mb.line.Count(); ++i) {
                const bool end = i == 0 || i == mb.line.Count() - 1;
                bool keep = end || mb.line[i].DistanceTo(line[line.Count() - 1]) >= minStep;
                if (!keep && i + 1 < mb.line.Count() && line.Count() >= 1) {
                    ON_3dVector a = mb.line[i] - mb.line[i - 1], b = mb.line[i + 1] - mb.line[i];
                    keep = a.Unitize() && b.Unitize() && a * b < std::cos(12 * ON_PI / 180);
                }
                if (!keep) continue;
                if (end && i > 0 && line.Count() > 1 && mb.line[i].DistanceTo(line[line.Count() - 1]) < 0.3 * minStep) {
                    line[line.Count() - 1] = mb.line[i];  // the last kept point too near the end: the end instead
                    if (i < int(mb.up.size())) ups.back() = mb.up[size_t(i)];
                    continue;
                }
                line.Append(mb.line[i]);
                ups.push_back(i < int(mb.up.size()) ? mb.up[size_t(i)] : ON_3dVector::ZAxis);
            }
        }
        const int n = line.Count();
        if (n < 2) continue;
        const std::vector<ON_2dPoint> prof = profile(s, mb.depth, mb.width > 0 ? mb.width : mb.depth);
        const int k = int(prof.size());
        const int base = m.m_V.Count();
        for (int i = 0; i < n; ++i) {
            ON_3dVector t = i == 0 ? line[1] - line[0] : i == n - 1 ? line[n - 1] - line[n - 2] : line[i + 1] - line[i - 1];
            if (!t.Unitize()) t = ON_3dVector::XAxis;
            ON_3dVector up = ups[size_t(i)];
            if (std::fabs(up * t) > 0.95) up = std::fabs(t.z) > 0.9 ? ON_3dVector::XAxis : ON_3dVector::ZAxis;
            up = up - (up * t) * t;
            if (!up.Unitize()) up = ON_3dVector::ZAxis;
            ON_3dVector across = ON_CrossProduct(t, up);
            across.Unitize();
            for (const ON_2dPoint& q : prof) m.m_V.Append(ON_3fPoint(line[i] + q.x * across + q.y * up));
        }
        for (int i = 0; i + 1 < n; ++i)
            for (int j = 0; j < k; ++j) {
                const int a = base + i * k + j, b = base + i * k + (j + 1) % k;
                m.SetQuad(m.m_F.Count(), a, a + k, b + k, b);  // (the profile runs clockwise seen along the line: faces outward)
            }
        // End caps (a fan; the I section's caps from its middle too, a fair look at that size).
        for (int end = 0; end < 2; ++end) {
            const int first = base + (end == 0 ? 0 : (n - 1) * k);
            const int c = m.m_V.Count();
            ON_3dPoint mid(0, 0, 0);
            for (int j = 0; j < k; ++j) mid += ON_3dPoint(m.m_V[first + j]);
            m.m_V.Append(ON_3fPoint(mid / double(k)));
            for (int j = 0; j < k; ++j) {
                const int a = first + j, b = first + (j + 1) % k;
                if (end == 0) m.SetTriangle(m.m_F.Count(), c, a, b);
                else m.SetTriangle(m.m_F.Count(), c, b, a);
            }
        }
    }
    if (m.m_F.Count()) {
        m.ComputeFaceNormals();
        m.ComputeVertexNormals();
    }
    return m;
}

std::string layoutReport(const LayoutResult& r, bool zh)
{
    std::string s;
    const double mpu = r.metersPerUnit;
    if (!r.ok) return r.error;
    const System* sys = r.system;
    if (zh) {
        s += "结构布置：" + (sys ? sys->nameZh + "（" + sys->id + "）" : std::string()) + "，材料 " + r.material + "\n";
        s += std::string("网格：") + gridNameZh(r.grid) + "，间距 " + metres(r.spacing * mpu) + "\n";
        for (const std::string& z : r.sizesZh) s += "  " + z + "\n";
        if (r.shellThickness > 0) s += "  壳厚 " + fmt("%.0f 毫米", r.shellThickness * mpu * 1000) + (r.shells.empty() ? "（没有画实体）" : "") + "\n";
        s += "构件总长 " + thousands(r.totalLength * mpu) + " 米：主结构 " + thousands((r.roleLength[0] + r.roleLength[4]) * mpu) + " 米，次结构 " +
             thousands((r.roleLength[1] + r.roleLength[2] + r.roleLength[5]) * mpu) + " 米，支座 " + thousands(r.roleLength[3] * mpu) + " 米\n";
        s += "节点 " + std::to_string(r.nodes.size()) + " 个，嵌板 " + std::to_string(r.panels) + " 块，其中不平的 " + std::to_string(r.nonPlanar) + " 块";
        if (r.nonPlanar) s += "（最大翘曲 " + fmt("%.0f 毫米", r.maxWarp * mpu * 1000) + "）";
        s += "\n";
        for (const auto& f : r.farthest)
            s += "表皮离主结构最远：" + metres(f.distance * mpu) + "，在 " + fmt("%.4g", f.skin.x) + "," + fmt("%.4g", f.skin.y) + "," + fmt("%.4g", f.skin.z) + "\n";
        for (const std::string& n : r.notesZh) s += n + "\n";
        s += "用时 " + fmt("%.0f", r.ms) + " 毫秒。\n";
    } else {
        s += "Structure layout: " + (sys ? sys->name + " (" + sys->id + ")" : std::string()) + ", " + r.material + "\n";
        s += std::string("Grid: ") + gridName(r.grid) + ", spacing " + metres(r.spacing * mpu) + "\n";
        for (const std::string& z : r.sizes) s += "  " + z + "\n";
        if (r.shellThickness > 0) s += "  Shell " + fmt("%.0f mm", r.shellThickness * mpu * 1000) + (r.shells.empty() ? " (no solid drawn)" : "") + "\n";
        s += "Total member length " + thousands(r.totalLength * mpu) + " m: primary " + thousands((r.roleLength[0] + r.roleLength[4]) * mpu) + " m, secondary " +
             thousands((r.roleLength[1] + r.roleLength[2] + r.roleLength[5]) * mpu) + " m, supports " + thousands(r.roleLength[3] * mpu) + " m\n";
        s += std::to_string(r.nodes.size()) + " nodes, " + std::to_string(r.panels) + " panels, " + std::to_string(r.nonPlanar) + " not flat";
        if (r.nonPlanar) s += " (largest warp " + fmt("%.0f mm", r.maxWarp * mpu * 1000) + ")";
        s += "\n";
        for (const auto& f : r.farthest)
            s += "Skin farthest from the frame: " + metres(f.distance * mpu) + " at " + fmt("%.4g", f.skin.x) + "," + fmt("%.4g", f.skin.y) + "," + fmt("%.4g", f.skin.z) + "\n";
        for (const std::string& n : r.notes) s += n + "\n";
        s += "Took " + fmt("%.0f", r.ms) + " ms.\n";
    }
    if (r.ok) s += quickReport(quick(r), zh);  // card 52D
    s += conceptNote();
    return s;
}

json::Value layoutJson(const LayoutResult& r)
{
    using json::Value;
    Value o = Value::object();
    o.set("ok", Value::boolean(r.ok));
    if (!r.ok) {
        o.set("error", Value::string(r.error));
        return o;
    }
    const double mpu = r.metersPerUnit;
    o.set("system", Value::string(r.system ? r.system->id : ""));
    o.set("name", Value::string(r.system ? r.system->name : ""));
    o.set("material", Value::string(r.material));
    o.set("grid", Value::string(gridKey(r.grid)));
    o.set("spacing_m", Value::number(std::round(r.spacing * mpu * 100) / 100));
    o.set("total_length_m", Value::number(std::round(r.totalLength * mpu * 10) / 10));
    Value roles = Value::object();
    for (int i = 0; i < 6; ++i) {
        if (!r.roleCount[i]) continue;
        Value v = Value::object();
        v.set("members", Value::number(r.roleCount[i]));
        v.set("length_m", Value::number(std::round(r.roleLength[i] * mpu * 10) / 10));
        roles.set(roleKey(Role(i)), v);
    }
    o.set("roles", roles);
    o.set("nodes", Value::number(double(r.nodes.size())));
    o.set("panels", Value::number(r.panels));
    o.set("panels_not_flat", Value::number(r.nonPlanar));
    o.set("max_warp_mm", Value::number(std::round(r.maxWarp * mpu * 1000)));
    if (r.shellThickness > 0) o.set("shell_mm", Value::number(std::round(r.shellThickness * mpu * 1000)));
    Value sizes = Value::array();
    for (const std::string& s : r.sizes) sizes.push(Value::string(s));
    o.set("sizes", sizes);
    Value um = Value::array();
    for (const UmbilicPoint& u : r.umbilics) {
        Value v = Value::object();
        v.set("at", Value::array({Value::number(u.at.x), Value::number(u.at.y), Value::number(u.at.z)}));
        v.set("radius_m", Value::number(std::round(u.radius * mpu * 100) / 100));
        um.push(v);
    }
    o.set("umbilics", um);
    Value far = Value::array();
    for (const auto& f : r.farthest) {
        Value v = Value::object();
        v.set("skin", Value::array({Value::number(f.skin.x), Value::number(f.skin.y), Value::number(f.skin.z)}));
        v.set("distance_m", Value::number(std::round(f.distance * mpu * 100) / 100));
        far.push(v);
    }
    if (!r.farthest.empty()) o.set("skin_farthest", far);
    Value notes = Value::array();
    for (const std::string& n : r.notes) notes.push(Value::string(n));
    o.set("notes", notes);
    o.set("ms", Value::number(std::round(r.ms)));
    o.set("quick", quickJson(quick(r)));  // card 52D
    o.set("concept", Value::string(conceptNote()));
    return o;
}

CompareRow compareRow(const LayoutResult& r, double score)
{
    CompareRow c;
    c.ok = r.ok;
    c.error = r.error;
    c.score = score;
    if (r.system) c.system = r.system->id, c.name = r.system->name, c.nameZh = r.system->nameZh;
    c.material = r.material;
    c.grid = gridKey(r.grid);
    c.lengthM = r.totalLength * r.metersPerUnit;
    c.nodes = int(r.nodes.size());
    c.panels = r.panels;
    c.nonPlanar = r.nonPlanar;
    c.members = int(r.members.size());
    c.shellMm = r.shellThickness * r.metersPerUnit * 1000;
    c.ms = r.ms;
    if (r.ok) {  // card 52D
        const Quick q = quick(r);
        if (const QuickSize* z = q.zone()) c.leaveMm = z->mm;
        c.outOfRange = q.failing;
    }
    return c;
}

std::string compareTable(const std::vector<CompareRow>& rows, bool zh)
{
    std::string s = zh ? "对比（概念方案）：\n体系 | 构件总长 | 节点 | 嵌板 | 不平的 | 壳厚 | 偏差 | 大概留 | 超出范围\n"
                       : "Comparison (concept only):\nSystem | members | nodes | panels | not flat | shell | deviation | leave | out of range\n";
    for (const CompareRow& c : rows) {
        if (!c.ok) {
            s += (zh ? c.nameZh : c.name) + " | " + c.error + "\n";
            continue;
        }
        s += (zh ? c.nameZh : c.name) + " | " + thousands(c.lengthM) + (zh ? " 米" : " m") + " | " + std::to_string(c.nodes) + " | " + std::to_string(c.panels) + " | " +
             std::to_string(c.nonPlanar) + " | " + (c.shellMm > 0 ? fmt(zh ? "%.0f 毫米" : "%.0f mm", c.shellMm) : std::string("-")) + " | " +
             (c.deviation >= 0 ? fmt("%.0f%%", c.deviation * 100) : std::string("-")) + " | " + (c.leaveMm > 0 ? depthText(c.leaveMm) : std::string("-")) + " | " +
             std::to_string(c.outOfRange) + "\n";
    }
    if (!rows.empty() && rows.front().deviation >= 0)
        s += zh ? "偏差是 52B 的找形偏差（九成分位数，占矢高），形体不变时各体系一样。\n"
                : "Deviation is 52B's (90th percentile, share of the rise): the same for every system on one form.\n";
    s += conceptNote();
    return s;
}

json::Value compareJson(const std::vector<CompareRow>& rows)
{
    using json::Value;
    Value a = Value::array();
    for (const CompareRow& c : rows) {
        Value o = Value::object();
        o.set("system", Value::string(c.system));
        o.set("name", Value::string(c.name));
        o.set("ok", Value::boolean(c.ok));
        if (!c.ok) o.set("error", Value::string(c.error));
        o.set("score", Value::number(std::round(c.score)));
        o.set("material", Value::string(c.material));
        o.set("grid", Value::string(c.grid));
        o.set("total_length_m", Value::number(std::round(c.lengthM * 10) / 10));
        o.set("members", Value::number(c.members));
        o.set("nodes", Value::number(c.nodes));
        o.set("panels", Value::number(c.panels));
        o.set("panels_not_flat", Value::number(c.nonPlanar));
        o.set("shell_mm", Value::number(std::round(c.shellMm)));
        o.set("deviation_pct", c.deviation >= 0 ? Value::number(std::round(c.deviation * 1000) / 10) : Value());
        o.set("leave_mm", Value::number(std::round(c.leaveMm)));  // card 52D
        o.set("out_of_range", Value::number(c.outOfRange));
        o.set("ms", Value::number(std::round(c.ms)));
        a.push(o);
    }
    return a;
}

}  // namespace dn::structure
