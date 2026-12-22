// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "IfcImport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/Import.h"

namespace dn {

namespace {

struct Ent {
    std::string type;
    std::string args;
};

struct Val {
    enum Kind { Nil, Star, Num, Str, Enum, Ref, List } kind = Nil;
    double num = 0;
    std::string text;
    int ref = 0;
    std::vector<Val> list;
};

std::string upper(std::string s)
{
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string slurp(const std::string& path)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

bool parseStep(const std::string& text, std::map<int, Ent>& ents, std::string& error)
{
    const size_t data = text.find("DATA;");
    if (data == std::string::npos) {
        error = "it is not an IFC STEP file.";
        return false;
    }
    size_t i = data + 5;
    const size_t n = text.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        if (i >= n) break;
        if (text.compare(i, 7, "ENDSEC;") == 0) break;
        if (text[i] != '#') {
            ++i;
            continue;
        }
        ++i;
        int id = 0;
        while (i < n && std::isdigit(static_cast<unsigned char>(text[i]))) id = id * 10 + (text[i++] - '0');
        while (i < n && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        if (i >= n || text[i] != '=') {
            error = "an IFC entity is missing '='.";
            return false;
        }
        ++i;
        while (i < n && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        const size_t typeAt = i;
        while (i < n && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_')) ++i;
        Ent e;
        e.type = upper(text.substr(typeAt, i - typeAt));
        while (i < n && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        if (i >= n || text[i] != '(') {
            error = "an IFC entity is missing '('.";
            return false;
        }
        const size_t argsAt = ++i;
        int depth = 1;
        bool inStr = false;
        while (i < n && depth > 0) {
            const char c = text[i];
            if (inStr) {
                if (c == '\'') {
                    if (i + 1 < n && text[i + 1] == '\'') i += 2;
                    else {
                        inStr = false;
                        ++i;
                    }
                } else
                    ++i;
                continue;
            }
            if (c == '\'') {
                inStr = true;
                ++i;
                continue;
            }
            if (c == '(') ++depth;
            else if (c == ')') --depth;
            ++i;
        }
        if (depth != 0) {
            error = "an IFC entity is not closed.";
            return false;
        }
        e.args = text.substr(argsAt, i - argsAt - 1);
        while (i < n && text[i] != ';') ++i;
        if (i < n) ++i;
        if (id > 0 && !e.type.empty()) ents[id] = std::move(e);
    }
    if (ents.empty()) {
        error = "the IFC file has no entities.";
        return false;
    }
    return true;
}

void skipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
}

Val parseVal(const std::string& s, size_t& i);

std::vector<Val> parseArgs(const std::string& s)
{
    std::vector<Val> out;
    size_t i = 0;
    skipWs(s, i);
    if (i >= s.size()) return out;
    while (i < s.size()) {
        out.push_back(parseVal(s, i));
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') ++i;
        else break;
    }
    return out;
}

Val parseVal(const std::string& s, size_t& i)
{
    skipWs(s, i);
    Val v;
    if (i >= s.size()) return v;
    if (s[i] == '$') {
        ++i;
        return v;
    }
    if (s[i] == '*') {
        v.kind = Val::Star;
        ++i;
        return v;
    }
    if (s[i] == '#') {
        v.kind = Val::Ref;
        ++i;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) v.ref = v.ref * 10 + (s[i++] - '0');
        return v;
    }
    if (s[i] == '\'') {
        v.kind = Val::Str;
        ++i;
        while (i < s.size()) {
            if (s[i] == '\'') {
                if (i + 1 < s.size() && s[i + 1] == '\'') {
                    v.text += '\'';
                    i += 2;
                } else {
                    ++i;
                    break;
                }
            } else
                v.text += s[i++];
        }
        return v;
    }
    if (s[i] == '.') {
        v.kind = Val::Enum;
        ++i;
        while (i < s.size() && s[i] != '.') v.text += s[i++];
        if (i < s.size() && s[i] == '.') ++i;
        return v;
    }
    if (s[i] == '(') {
        v.kind = Val::List;
        ++i;
        skipWs(s, i);
        if (i < s.size() && s[i] == ')') {
            ++i;
            return v;
        }
        while (i < s.size()) {
            v.list.push_back(parseVal(s, i));
            skipWs(s, i);
            if (i < s.size() && s[i] == ',') {
                ++i;
                continue;
            }
            if (i < s.size() && s[i] == ')') {
                ++i;
                break;
            }
            break;
        }
        return v;
    }
    // A typed value such as IFCLENGTHMEASURE(25.4) or IFCBOOLEAN(.T.).
    if (std::isalpha(static_cast<unsigned char>(s[i]))) {
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
        skipWs(s, i);
        if (i < s.size() && s[i] == '(') {
            ++i;
            v = parseVal(s, i);
            skipWs(s, i);
            if (i < s.size() && s[i] == ')') ++i;
            return v;
        }
        return v;
    }
    v.kind = Val::Num;
    const char* begin = s.c_str() + i;
    char* end = nullptr;
    v.num = std::strtod(begin, &end);
    i = size_t(end - s.c_str());
    return v;
}

const Ent* entOf(const std::map<int, Ent>& ents, int id)
{
    auto it = ents.find(id);
    return it == ents.end() ? nullptr : &it->second;
}

std::vector<Val> argsOf(const std::map<int, Ent>& ents, int id)
{
    const Ent* e = entOf(ents, id);
    return e ? parseArgs(e->args) : std::vector<Val>{};
}

int refAt(const std::vector<Val>& a, size_t i)
{
    return i < a.size() && a[i].kind == Val::Ref ? a[i].ref : 0;
}

std::string strAt(const std::vector<Val>& a, size_t i)
{
    return i < a.size() && a[i].kind == Val::Str ? a[i].text : std::string();
}

double numAt(const std::vector<Val>& a, size_t i, double fallback = 0)
{
    return i < a.size() && a[i].kind == Val::Num ? a[i].num : fallback;
}

ON_3dPoint pointOf(const std::map<int, Ent>& ents, int id)
{
    const auto a = argsOf(ents, id);
    if (a.empty() || a[0].kind != Val::List) return ON_3dPoint::Origin;
    const auto& c = a[0].list;
    return ON_3dPoint(c.size() > 0 ? c[0].num : 0, c.size() > 1 ? c[1].num : 0, c.size() > 2 ? c[2].num : 0);
}

ON_3dVector dirOf(const std::map<int, Ent>& ents, int id, ON_3dVector fallback)
{
    if (!id) return fallback;
    const auto a = argsOf(ents, id);
    if (a.empty() || a[0].kind != Val::List) return fallback;
    const auto& c = a[0].list;
    ON_3dVector d(c.size() > 0 ? c[0].num : 0, c.size() > 1 ? c[1].num : 0, c.size() > 2 ? c[2].num : 0);
    if (!d.Unitize()) return fallback;
    return d;
}

ON_Xform axis2Placement3d(const std::map<int, Ent>& ents, int id)
{
    ON_Xform xf = ON_Xform::IdentityTransformation;
    if (!id) return xf;
    const Ent* e = entOf(ents, id);
    if (!e) return xf;
    const auto a = parseArgs(e->args);
    ON_3dPoint origin = ON_3dPoint::Origin;
    if (refAt(a, 0)) origin = pointOf(ents, refAt(a, 0));
    ON_3dVector z = dirOf(ents, refAt(a, 1), ON_3dVector::ZAxis);
    ON_3dVector x = dirOf(ents, refAt(a, 2), ON_3dVector::XAxis);
    ON_3dVector y = ON_CrossProduct(z, x);
    if (!y.Unitize()) {
        x = ON_CrossProduct(ON_3dVector::YAxis, z);
        if (!x.Unitize()) x = ON_3dVector::XAxis;
        y = ON_CrossProduct(z, x);
        y.Unitize();
    }
    x = ON_CrossProduct(y, z);
    x.Unitize();
    xf.m_xform[0][0] = x.x;
    xf.m_xform[1][0] = x.y;
    xf.m_xform[2][0] = x.z;
    xf.m_xform[0][1] = y.x;
    xf.m_xform[1][1] = y.y;
    xf.m_xform[2][1] = y.z;
    xf.m_xform[0][2] = z.x;
    xf.m_xform[1][2] = z.y;
    xf.m_xform[2][2] = z.z;
    xf.m_xform[0][3] = origin.x;
    xf.m_xform[1][3] = origin.y;
    xf.m_xform[2][3] = origin.z;
    return xf;
}

ON_Xform localPlacement(const std::map<int, Ent>& ents, int id, std::set<int>& seen)
{
    if (!id || !seen.insert(id).second) return ON_Xform::IdentityTransformation;
    const Ent* e = entOf(ents, id);
    if (!e || e->type != "IFCLOCALPLACEMENT") return ON_Xform::IdentityTransformation;
    const auto a = parseArgs(e->args);
    ON_Xform parent = localPlacement(ents, refAt(a, 0), seen);
    ON_Xform rel = axis2Placement3d(ents, refAt(a, 1));
    return parent * rel;
}

ON_Xform mappedTarget(const std::map<int, Ent>& ents, int id)
{
    ON_Xform xf = ON_Xform::IdentityTransformation;
    const Ent* e = entOf(ents, id);
    if (!e) return xf;
    const auto a = parseArgs(e->args);
    ON_3dVector x = dirOf(ents, refAt(a, 0), ON_3dVector::XAxis);
    ON_3dVector y = dirOf(ents, refAt(a, 1), ON_3dVector::YAxis);
    ON_3dPoint origin = refAt(a, 2) ? pointOf(ents, refAt(a, 2)) : ON_3dPoint::Origin;
    const double scale = a.size() > 3 && a[3].kind == Val::Num ? a[3].num : 1;
    ON_3dVector z = dirOf(ents, refAt(a, 4), ON_CrossProduct(x, y));
    if (!z.Unitize()) z = ON_3dVector::ZAxis;
    y = ON_CrossProduct(z, x);
    y.Unitize();
    x = ON_CrossProduct(y, z);
    x.Unitize();
    xf.m_xform[0][0] = x.x * scale;
    xf.m_xform[1][0] = x.y * scale;
    xf.m_xform[2][0] = x.z * scale;
    xf.m_xform[0][1] = y.x * scale;
    xf.m_xform[1][1] = y.y * scale;
    xf.m_xform[2][1] = y.z * scale;
    xf.m_xform[0][2] = z.x * scale;
    xf.m_xform[1][2] = z.y * scale;
    xf.m_xform[2][2] = z.z * scale;
    xf.m_xform[0][3] = origin.x;
    xf.m_xform[1][3] = origin.y;
    xf.m_xform[2][3] = origin.z;
    return xf;
}

void addTri(ON_Mesh& mesh, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const int i = mesh.m_V.Count();
    mesh.m_V.Append(ON_3fPoint(a));
    mesh.m_V.Append(ON_3fPoint(b));
    mesh.m_V.Append(ON_3fPoint(c));
    mesh.m_F.Append(ON_MeshFace{i, i + 1, i + 2, i + 2});
}

void addPoly(ON_Mesh& mesh, const std::vector<ON_3dPoint>& pts)
{
    if (pts.size() < 3) return;
    for (size_t i = 1; i + 1 < pts.size(); ++i) addTri(mesh, pts[0], pts[i], pts[i + 1]);
}

std::vector<ON_3dPoint> pointList3d(const std::map<int, Ent>& ents, int id)
{
    std::vector<ON_3dPoint> pts;
    const auto a = argsOf(ents, id);
    if (a.empty() || a[0].kind != Val::List) return pts;
    for (const Val& row : a[0].list) {
        if (row.kind != Val::List) continue;
        pts.emplace_back(row.list.size() > 0 ? row.list[0].num : 0, row.list.size() > 1 ? row.list[1].num : 0,
                         row.list.size() > 2 ? row.list[2].num : 0);
    }
    return pts;
}

void tessellated(const std::map<int, Ent>& ents, int id, ON_Mesh& mesh)
{
    const Ent* e = entOf(ents, id);
    if (!e) return;
    const auto a = parseArgs(e->args);
    const auto pts = pointList3d(ents, refAt(a, 0));
    auto at = [&](int oneBased) -> ON_3dPoint {
        const int i = oneBased - 1;
        return i >= 0 && i < int(pts.size()) ? pts[size_t(i)] : ON_3dPoint::Origin;
    };
    if (e->type == "IFCTRIANGULATEDFACESET") {
        if (a.size() < 4 || a[3].kind != Val::List) return;
        for (const Val& tri : a[3].list) {
            if (tri.kind != Val::List || tri.list.size() < 3) continue;
            addTri(mesh, at(int(tri.list[0].num)), at(int(tri.list[1].num)), at(int(tri.list[2].num)));
        }
        return;
    }
    if (e->type == "IFCPOLYGONALFACESET" && a.size() > 2 && a[2].kind == Val::List) {
        for (const Val& face : a[2].list) {
            if (face.kind != Val::Ref) continue;
            const auto fa = argsOf(ents, face.ref);
            if (fa.empty() || fa[0].kind != Val::List) continue;
            std::vector<ON_3dPoint> poly;
            for (const Val& ix : fa[0].list) poly.push_back(at(int(ix.num)));
            addPoly(mesh, poly);
        }
    }
}

void faceted(const std::map<int, Ent>& ents, int shellId, ON_Mesh& mesh)
{
    const auto shell = argsOf(ents, shellId);
    if (shell.empty() || shell[0].kind != Val::List) return;
    for (const Val& face : shell[0].list) {
        if (face.kind != Val::Ref) continue;
        const auto fa = argsOf(ents, face.ref);
        if (fa.empty() || fa[0].kind != Val::List) continue;
        for (const Val& bound : fa[0].list) {
            if (bound.kind != Val::Ref) continue;
            const Ent* be = entOf(ents, bound.ref);
            if (!be) continue;
            const auto ba = parseArgs(be->args);
            const int loop = refAt(ba, 0);
            const auto la = argsOf(ents, loop);
            if (la.empty() || la[0].kind != Val::List) continue;
            std::vector<ON_3dPoint> poly;
            for (const Val& p : la[0].list)
                if (p.kind == Val::Ref) poly.push_back(pointOf(ents, p.ref));
            if (be->type == "IFCFACEBOUND" && ba.size() > 1 && ba[1].kind == Val::Enum && ba[1].text == "F")
                std::reverse(poly.begin(), poly.end());
            addPoly(mesh, poly);
            break;  // outer bound only
        }
    }
}

std::vector<ON_2dPoint> profileLoop(const std::map<int, Ent>& ents, int curveId)
{
    std::vector<ON_2dPoint> pts;
    const Ent* e = entOf(ents, curveId);
    if (!e) return pts;
    const auto a = parseArgs(e->args);
    if (e->type == "IFCPOLYLINE" && !a.empty() && a[0].kind == Val::List) {
        for (const Val& p : a[0].list) {
            if (p.kind != Val::Ref) continue;
            const ON_3dPoint q = pointOf(ents, p.ref);
            pts.emplace_back(q.x, q.y);
        }
    } else if (e->type == "IFCINDEXEDPOLYCURVE" && refAt(a, 0)) {
        const auto list = argsOf(ents, refAt(a, 0));
        if (!list.empty() && list[0].kind == Val::List) {
            for (const Val& row : list[0].list) {
                if (row.kind != Val::List) continue;
                pts.emplace_back(row.list.size() > 0 ? row.list[0].num : 0, row.list.size() > 1 ? row.list[1].num : 0);
            }
        }
    }
    if (pts.size() > 2 && pts.front().DistanceTo(pts.back()) < 1e-9) pts.pop_back();
    return pts;
}

void extruded(const std::map<int, Ent>& ents, int id, ON_Mesh& mesh)
{
    const auto a = argsOf(ents, id);
    const int profile = refAt(a, 0);
    const Ent* pe = entOf(ents, profile);
    if (!pe) return;
    const auto pa = parseArgs(pe->args);
    std::vector<ON_2dPoint> loop;
    if (pe->type == "IFCRECTANGLEPROFILEDEF") {
        const double hx = numAt(pa, 3) * 0.5, hy = numAt(pa, 4) * 0.5;
        loop = {ON_2dPoint(-hx, -hy), ON_2dPoint(hx, -hy), ON_2dPoint(hx, hy), ON_2dPoint(-hx, hy)};
    } else if (pe->type == "IFCCIRCLEPROFILEDEF") {
        const double r = numAt(pa, 3);
        const int n = 24;
        for (int i = 0; i < n; ++i) {
            const double t = (2.0 * ON_PI * i) / n;
            loop.emplace_back(r * std::cos(t), r * std::sin(t));
        }
    } else if (pe->type == "IFCARBITRARYCLOSEDPROFILEDEF") {
        loop = profileLoop(ents, refAt(pa, 2));
    }
    if (loop.size() < 3) return;
    const double depth = numAt(a, 3);
    ON_3dVector dir = dirOf(ents, refAt(a, 2), ON_3dVector::ZAxis);
    const ON_Xform pos = axis2Placement3d(ents, refAt(a, 1));
    // Profile position, when it is a 2D placement, shifts the loop in the profile plane.
    ON_Xform profileXf = ON_Xform::IdentityTransformation;
    const int profilePlace = pe->type == "IFCARBITRARYCLOSEDPROFILEDEF" ? 0 : 2;
    (void)profilePlace;
    if (pe->type != "IFCARBITRARYCLOSEDPROFILEDEF" && refAt(pa, 2)) {
        const Ent* pl = entOf(ents, refAt(pa, 2));
        if (pl && pl->type == "IFCAXIS2PLACEMENT2D") {
            const auto la = parseArgs(pl->args);
            const ON_3dPoint o = refAt(la, 0) ? pointOf(ents, refAt(la, 0)) : ON_3dPoint::Origin;
            ON_3dVector x = dirOf(ents, refAt(la, 1), ON_3dVector::XAxis);
            ON_3dVector y(-x.y, x.x, 0);
            profileXf.m_xform[0][0] = x.x;
            profileXf.m_xform[1][0] = x.y;
            profileXf.m_xform[0][1] = y.x;
            profileXf.m_xform[1][1] = y.y;
            profileXf.m_xform[0][3] = o.x;
            profileXf.m_xform[1][3] = o.y;
        }
    }
    std::vector<ON_3dPoint> bottom, top;
    for (ON_2dPoint p : loop) {
        ON_3dPoint q(p.x, p.y, 0);
        q.Transform(profileXf);
        ON_3dPoint b = q;
        ON_3dPoint t = q + dir * depth;
        b.Transform(pos);
        t.Transform(pos);
        bottom.push_back(b);
        top.push_back(t);
    }
    addPoly(mesh, bottom);
    std::vector<ON_3dPoint> topRev = top;
    std::reverse(topRev.begin(), topRev.end());
    addPoly(mesh, topRev);
    for (size_t i = 0; i < bottom.size(); ++i) {
        const size_t j = (i + 1) % bottom.size();
        addTri(mesh, bottom[i], bottom[j], top[j]);
        addTri(mesh, bottom[i], top[j], top[i]);
    }
}

void appendItem(const std::map<int, Ent>& ents, int id, const ON_Xform& xf, ON_Mesh& mesh, std::set<int>& seen, int& skipped);

void appendRepresentation(const std::map<int, Ent>& ents, int repId, const ON_Xform& xf, ON_Mesh& mesh, std::set<int>& seen, int& skipped)
{
    const Ent* e = entOf(ents, repId);
    if (!e) return;
    const auto a = parseArgs(e->args);
    if (e->type == "IFCPRODUCTDEFINITIONSHAPE") {
        if (a.size() > 2 && a[2].kind == Val::List)
            for (const Val& r : a[2].list)
                if (r.kind == Val::Ref) appendRepresentation(ents, r.ref, xf, mesh, seen, skipped);
        return;
    }
    if (e->type == "IFCSHAPEREPRESENTATION" || e->type == "IFCTOPOLOGYREPRESENTATION") {
        if (a.size() > 3 && a[3].kind == Val::List)
            for (const Val& item : a[3].list)
                if (item.kind == Val::Ref) appendItem(ents, item.ref, xf, mesh, seen, skipped);
    }
}

void appendItem(const std::map<int, Ent>& ents, int id, const ON_Xform& xf, ON_Mesh& mesh, std::set<int>& seen, int& skipped)
{
    if (!id || !seen.insert(id).second) return;
    const Ent* e = entOf(ents, id);
    if (!e) return;
    ON_Mesh piece;
    if (e->type == "IFCTRIANGULATEDFACESET" || e->type == "IFCPOLYGONALFACESET") tessellated(ents, id, piece);
    else if (e->type == "IFCFACETEDBREP" || e->type == "IFCFACETEDBREPWITHVOIDS") {
        const auto a = parseArgs(e->args);
        faceted(ents, refAt(a, 0), piece);
    } else if (e->type == "IFCFACEBASEDSURFACEMODEL" || e->type == "IFCSHELLBASEDSURFACEMODEL") {
        const auto a = parseArgs(e->args);
        if (!a.empty() && a[0].kind == Val::List)
            for (const Val& s : a[0].list)
                if (s.kind == Val::Ref) faceted(ents, s.ref, piece);
    } else if (e->type == "IFCEXTRUDEDAREASOLID") extruded(ents, id, piece);
    else if (e->type == "IFCMAPPEDITEM") {
        const auto a = parseArgs(e->args);
        const int mapId = refAt(a, 0);
        const auto ma = argsOf(ents, mapId);
        ON_Xform origin = axis2Placement3d(ents, refAt(ma, 0));
        ON_Xform target = mappedTarget(ents, refAt(a, 1));
        appendRepresentation(ents, refAt(ma, 1), xf * target * origin, mesh, seen, skipped);
        return;
    } else if (e->type == "IFCBOOLEANCLIPPINGRESULT" || e->type == "IFCBOOLEANRESULT") {
        const auto a = parseArgs(e->args);
        appendItem(ents, refAt(a, 1), xf, mesh, seen, skipped);
        ++skipped;
        return;
    } else {
        ++skipped;
        return;
    }
    if (!xf.IsIdentity()) piece.Transform(xf);
    mesh.Append(piece);
}

bool productType(const std::string& type)
{
    static const char* skip[] = {"IFCPROJECT", "IFCSITE", "IFCBUILDING", "IFCBUILDINGSTOREY", "IFCSPACE", "IFCOPENINGELEMENT",
                                 "IFCANNOTATION", "IFCGRID", "IFCVIRTUALELEMENT"};
    for (const char* s : skip)
        if (type == s) return false;
    return type.rfind("IFC", 0) == 0;
}

std::string typeLabel(const std::string& type)
{
    if (type.size() < 4) return type;
    std::string s = type.substr(3);
    for (size_t i = 1; i < s.size(); ++i) s[i] = char(std::tolower(static_cast<unsigned char>(s[i])));
    return "Ifc" + s;
}

void readUnits(const std::map<int, Ent>& ents, ON::LengthUnitSystem& units, std::string& label)
{
    units = ON::LengthUnitSystem::Meters;
    label = "METRE";
    for (const auto& [id, e] : ents) {
        if (e.type != "IFCSIUNIT") continue;
        const auto a = parseArgs(e.args);
        if (a.size() < 4 || a[1].kind != Val::Enum || a[1].text != "LENGTHUNIT") continue;
        const std::string prefix = a[2].kind == Val::Enum ? a[2].text : "";
        const std::string name = a[3].kind == Val::Enum ? a[3].text : "";
        if (name != "METRE") continue;
        if (prefix == "MILLI") {
            units = ON::LengthUnitSystem::Millimeters;
            label = "MILLI.METRE";
        } else if (prefix == "CENTI") {
            units = ON::LengthUnitSystem::Centimeters;
            label = "CENTI.METRE";
        } else if (prefix.empty()) {
            units = ON::LengthUnitSystem::Meters;
            label = "METRE";
        }
        return;
    }
    for (const auto& [id, e] : ents) {
        if (e.type != "IFCCONVERSIONBASEDUNIT") continue;
        const auto a = parseArgs(e.args);
        if (a.size() < 4 || a[1].kind != Val::Enum || a[1].text != "LENGTHUNIT") continue;
        // ConversionFactor is IfcMeasureWithUnit: ValueComponent, UnitComponent.
        const auto m = argsOf(ents, refAt(a, 3));
        double metres = 0;
        if (!m.empty() && m[0].kind == Val::Num) metres = m[0].num;
        else if (!m.empty() && m[0].kind == Val::List && !m[0].list.empty()) metres = m[0].list[0].num;
        if (metres > 0.3 && metres < 0.31) {
            units = ON::LengthUnitSystem::Feet;
            label = "FOOT";
            return;
        }
        if (metres > 0.025 && metres < 0.026) {
            units = ON::LengthUnitSystem::Inches;
            label = "INCH";
            return;
        }
    }
}

}  // namespace

bool importIfc(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids, std::string& report)
{
    if (!std::filesystem::exists(std::filesystem::u8path(path))) {
        report = "There is no file " + path + ".";
        return false;
    }
    const std::string text = slurp(path);
    std::map<int, Ent> ents;
    std::string error;
    if (!parseStep(text, ents, error)) {
        report = "Could not read " + std::filesystem::path(path).filename().string() + ": " + error;
        return false;
    }
    ON::LengthUnitSystem fileUnits = ON::LengthUnitSystem::Meters;
    std::string unitLabel;
    readUnits(ents, fileUnits, unitLabel);
    const double s = unitScale(fileUnits, doc.units());
    const ON_Xform xf = place * ON_Xform::DiagonalTransformation(s);

    int skipped = 0, empty = 0;
    for (const auto& [id, e] : ents) {
        if (!productType(e.type)) continue;
        const auto a = parseArgs(e.args);
        if (a.size() < 7) continue;
        const int shape = refAt(a, 6);
        const Ent* shapeEnt = entOf(ents, shape);
        if (!shapeEnt || shapeEnt->type != "IFCPRODUCTDEFINITIONSHAPE") continue;
        ON_Mesh mesh;
        std::set<int> seenPlace, seenItem;
        const ON_Xform placed = xf * localPlacement(ents, refAt(a, 5), seenPlace);
        appendRepresentation(ents, shape, placed, mesh, seenItem, skipped);
        if (mesh.FaceCount() == 0) {
            ++empty;
            continue;
        }
        mesh.CombineIdenticalVertices(true, true);
        mesh.ComputeFaceNormals();
        mesh.ComputeVertexNormals();
        const ObjectId oid = doc.add(mesh);
        if (!oid) continue;
        const std::string name = strAt(a, 2);
        const std::string description = strAt(a, 3);
        const std::string objectType = strAt(a, 4);
        if (!name.empty()) doc.setObjectName(oid, name);
        std::vector<std::pair<std::string, std::string>> user;
        if (!name.empty()) user.push_back({"IfcName", name});
        user.push_back({"IfcType", objectType.empty() ? typeLabel(e.type) : objectType});
        if (!description.empty()) user.push_back({"IfcDescription", description});
        doc.setObjectUserStrings(oid, std::move(user));
        ids.push_back(oid);
    }
    if (ids.empty()) {
        report = "Nothing imported from " + std::filesystem::path(path).filename().string() +
                 ": no building element had a readable shape (tessellation, faceted brep, extrusion or mapped item).";
        return false;
    }
    report = "Imported " + std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") + " from " +
             std::filesystem::path(path).filename().string() + " (IFC, " + unitLabel + ").";
    if (s != 1) {
        char buf[120];
        std::snprintf(buf, sizeof buf, " Scaled by %g to the model's units.", s);
        report += buf;
    }
    if (empty) report += " " + std::to_string(empty) + (empty == 1 ? " element had" : " elements had") + " no readable shape.";
    if (skipped) report += " " + std::to_string(skipped) + (skipped == 1 ? " shape was" : " shapes were") +
                           " left unread or only partly read.";
    return true;
}

}  // namespace dn
