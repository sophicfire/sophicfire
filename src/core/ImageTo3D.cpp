// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/ImageTo3D.h"

#include <cstdio>
#include <cstdlib>

#include "opennurbs.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

// The text after `key` up to the first of `stops` (or the end); empty when `key` is not there.
std::string after(const std::string& s, const std::string& key, const char* stops)
{
    const size_t at = s.find(key);
    if (at == std::string::npos) return {};
    const size_t from = at + key.size();
    const size_t end = s.find_first_of(stops, from);
    return s.substr(from, end == std::string::npos ? std::string::npos : end - from);
}

}  // namespace

std::string imageTo3DImportArgs(const std::string& path, double height)
{
    std::string a = "\"" + path + "\" AsReference=Yes Orient=Yes Layer=\"" + kImageTo3DLayer + "\"";
    if (height > 0) a += " Height=" + num(height);
    return a;
}

ImageTo3DResult imageTo3DResult(const Document& doc, const std::vector<ObjectId>& ids, const std::string& report)
{
    ImageTo3DResult r;
    ON_BoundingBox box;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        ++r.objects;
        if (const auto* m = ON_Mesh::Cast(o->geometry.get())) r.faces += m->FaceCount();
        box.Union(o->geometry->BoundingBox());
    }
    if (box.IsValid()) {
        const ON_3dVector d = box.Diagonal();
        r.sx = d.x, r.sy = d.y, r.sz = d.z;
    }
    r.turned = after(report, "Put right (Orient): turned ", ";.");
    const std::string scale = after(report, "; scaled by ", " ;");
    if (!scale.empty()) r.scale = std::atof(scale.c_str());
    r.mirror = after(report, "Mirror plane: ", "(,.");
    while (!r.mirror.empty() && r.mirror.back() == ' ') r.mirror.pop_back();
    const std::string turn = after(report, "; turned ", " ");
    if (!r.mirror.empty() && report.find("moved so it is x = 0") != std::string::npos) {
        r.mirrorAligned = true;
        r.mirrorTurn = std::atof(turn.c_str());
    }
    return r;
}

std::string imageTo3DLine(const ImageTo3DResult& r)
{
    std::string s = std::to_string(r.faces) + " faces, " + num(r.sx) + " x " + num(r.sy) + " x " + num(r.sz) + "; turned " +
                    (r.turned.empty() ? std::string("none") : r.turned) + "; " +
                    (r.scale > 0 ? "scaled by " + num(r.scale) : std::string("not scaled")) + "; mirror plane: ";
    if (r.mirror.empty()) s += "none found";
    else s += r.mirror + (r.mirrorAligned ? ", turned " + num(r.mirrorTurn) + " degrees onto x = 0" : ", left as it was");
    return s + ".";
}

}  // namespace dn
