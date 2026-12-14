// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N (docs/commands/model_inputs_nodes.md): importers as nodes. 3dm files through DNURBS's own reader;
// pictures through the window's picture reader (or our small BMP / PPM reader); point lists from text; GIS shapefiles
// (.shp) with our own small reader of points, polylines and polygons (the format's public description; no outside
// library); Protein Data Bank files (.pdb) by their fixed columns; text files line by line. Files are read again when
// they change on disk.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/SpecialInputs.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::special {

namespace {

std::vector<unsigned char> readBytes(const std::string& path)
{
    std::ifstream f(std::filesystem::path(path), std::ios::binary);
    return std::vector<unsigned char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

unsigned le32(const unsigned char* p) { return unsigned(p[0]) | unsigned(p[1]) << 8 | unsigned(p[2]) << 16 | unsigned(p[3]) << 24; }
unsigned le16(const unsigned char* p) { return unsigned(p[0]) | unsigned(p[1]) << 8; }

// Uncompressed 24- or 32-bit BMP.
bool readBmp(const std::vector<unsigned char>& b, Image& img)
{
    if (b.size() < 54 || b[0] != 'B' || b[1] != 'M') return false;
    const unsigned offset = le32(&b[10]);
    const int w = int(le32(&b[18]));
    int h = int(le32(&b[22]));
    const unsigned bpp = le16(&b[28]), compression = le32(&b[30]);
    if ((bpp != 24 && bpp != 32) || (compression != 0 && compression != 3) || w <= 0 || h == 0) return false;
    const bool bottomUp = h > 0;
    h = std::abs(h);
    const size_t row = (size_t(w) * bpp / 8 + 3) & ~size_t(3);
    if (offset + row * size_t(h) > b.size()) return false;
    img.width = w;
    img.height = h;
    img.argb.assign(size_t(w) * size_t(h), 0);
    for (int y = 0; y < h; ++y) {
        const unsigned char* r = &b[offset + row * size_t(bottomUp ? h - 1 - y : y)];
        for (int x = 0; x < w; ++x) {
            const unsigned char* p = r + size_t(x) * bpp / 8;
            const unsigned a = bpp == 32 ? p[3] : 255;
            img.argb[size_t(y) * size_t(w) + size_t(x)] = a << 24 | unsigned(p[2]) << 16 | unsigned(p[1]) << 8 | p[0];
        }
    }
    return true;
}

// PPM of 8 bits: binary (P6) or plain text (P3).
bool readPpm(const std::vector<unsigned char>& b, Image& img)
{
    if (b.size() < 8 || b[0] != 'P' || (b[1] != '6' && b[1] != '3')) return false;  // P3 (card 77F): the numbers as text
    size_t at = 2;
    auto token = [&]() -> long {
        while (at < b.size()) {
            if (b[at] == '#')
                while (at < b.size() && b[at] != '\n') ++at;
            else if (std::isspace(b[at])) ++at;
            else break;
        }
        long v = 0;
        while (at < b.size() && std::isdigit(b[at])) v = v * 10 + (b[at++] - '0');
        return v;
    };
    const long w = token(), h = token(), mx = token();
    if (w <= 0 || h <= 0 || mx != 255) return false;
    std::vector<unsigned char> plain;
    if (b[1] == '3') {
        if (size_t(w) * size_t(h) > b.size()) return false;
        for (long i = 0; i < w * h * 3; ++i) plain.push_back(static_cast<unsigned char>(std::min(token(), 255L)));
        at = 0;
    } else {
        ++at;
        if (at + size_t(w * h * 3) > b.size()) return false;
    }
    const std::vector<unsigned char>& px = plain.empty() ? b : plain;
    img.width = int(w);
    img.height = int(h);
    img.argb.resize(size_t(w * h));
    for (size_t i = 0; i < img.argb.size(); ++i) {
        const unsigned char* p = &px[at + i * 3];
        img.argb[i] = 0xff000000u | unsigned(p[0]) << 16 | unsigned(p[1]) << 8 | p[2];
    }
    return true;
}

}  // namespace

std::shared_ptr<const Image> loadImage(const std::string& path, std::string& error)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (path.empty()) return error = tr("Choose a picture first."), nullptr;
    const auto when = fs::last_write_time(fs::path(path), ec);
    if (ec) return error = tr("Cannot read %1.", path), nullptr;
    static std::mutex m;
    static std::map<std::string, std::pair<fs::file_time_type, std::shared_ptr<const Image>>> cache;
    {
        std::lock_guard<std::mutex> lock(m);
        const auto it = cache.find(path);
        if (it != cache.end() && it->second.first == when) return it->second.second;
    }
    auto img = std::make_shared<Image>();
    bool ok = false;
    if (model::modelHooks().readImage) ok = model::modelHooks().readImage(path, img->width, img->height, img->argb);
    if (!ok) {
        const auto bytes = readBytes(path);
        ok = readBmp(bytes, *img) || readPpm(bytes, *img);
    }
    if (!ok || img->width <= 0 || img->height <= 0 || img->argb.size() != size_t(img->width) * size_t(img->height))
        return error = tr("Cannot read the picture %1.", path), nullptr;
    std::lock_guard<std::mutex> lock(m);
    if (cache.size() > 16) cache.clear();
    cache[path] = {when, img};
    return img;
}

}  // namespace dn::nodes::special

namespace dn::nodes::kindlib {

using namespace dn::nodes::model;

namespace {

[[maybe_unused]] const char* const kImportWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Import"), QT_TRANSLATE_NOOP("DNURBS", "Import 3DM"), QT_TRANSLATE_NOOP("DNURBS", "Import Content"),
    QT_TRANSLATE_NOOP("DNURBS", "Import Image"), QT_TRANSLATE_NOOP("DNURBS", "Import Coordinates"), QT_TRANSLATE_NOOP("DNURBS", "Import SHP"),
    QT_TRANSLATE_NOOP("DNURBS", "Import PDB"), QT_TRANSLATE_NOOP("DNURBS", "Read File"), QT_TRANSLATE_NOOP("DNURBS", "Object Details"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Geometry"), QT_TRANSLATE_NOOP("DNURBS", "Linetypes"), QT_TRANSLATE_NOOP("DNURBS", "Hatch Patterns"),
    QT_TRANSLATE_NOOP("DNURBS", "Styles"), QT_TRANSLATE_NOOP("DNURBS", "Blocks"), QT_TRANSLATE_NOOP("DNURBS", "Mesh"), QT_TRANSLATE_NOOP("DNURBS", "X Samples"),
    QT_TRANSLATE_NOOP("DNURBS", "Y Samples"), QT_TRANSLATE_NOOP("DNURBS", "Separator"), QT_TRANSLATE_NOOP("DNURBS", "Comment"), QT_TRANSLATE_NOOP("DNURBS", "X Index"),
    QT_TRANSLATE_NOOP("DNURBS", "Y Index"), QT_TRANSLATE_NOOP("DNURBS", "Z Index"), QT_TRANSLATE_NOOP("DNURBS", "Curves"), QT_TRANSLATE_NOOP("DNURBS", "Regions"),
    QT_TRANSLATE_NOOP("DNURBS", "Records"), QT_TRANSLATE_NOOP("DNURBS", "Atoms"), QT_TRANSLATE_NOOP("DNURBS", "Elements"), QT_TRANSLATE_NOOP("DNURBS", "Residues"),
    QT_TRANSLATE_NOOP("DNURBS", "Chains"), QT_TRANSLATE_NOOP("DNURBS", "Bonds"), QT_TRANSLATE_NOOP("DNURBS", "Lines"), QT_TRANSLATE_NOOP("DNURBS", "Referenced"),
    QT_TRANSLATE_NOOP("DNURBS", "Available"),
};

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return s.Array() ? std::string(s.Array()) : std::string();
}

// A file read once per change time (3dm files are worth keeping).
std::shared_ptr<const Document> loadModel(const std::string& path, std::string& error)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (path.empty()) return error = tr("Choose a file first."), nullptr;
    const auto when = fs::last_write_time(fs::path(path), ec);
    if (ec) return error = tr("Cannot read %1.", path), nullptr;
    static std::mutex m;
    static std::map<std::string, std::pair<fs::file_time_type, std::shared_ptr<const Document>>> cache;
    {
        std::lock_guard<std::mutex> lock(m);
        const auto it = cache.find(path);
        if (it != cache.end() && it->second.first == when) return it->second.second;
    }
    auto doc = std::make_shared<Document>();
    std::string why;
    if (!read3dm(*doc, path, &why)) return error = tr("Cannot read %1: %2", path, why), nullptr;
    std::lock_guard<std::mutex> lock(m);
    if (cache.size() > 8) cache.clear();
    cache[path] = {when, doc};
    return doc;
}

// Card 77F: a file in other units comes in at its real size (a 3 m wall of a metre file is 3000 in a millimetre model).
void toModelUnits(ON_Geometry& g, const Document& file, const Document* model)
{
    if (!model) return;
    const double k = ON::UnitScale(file.units(), model->units());
    if (k > 0 && std::abs(k - 1) > 1e-12) g.Transform(ON_Xform::DiagonalTransformation(k));
}

NodeKind import3dm()
{
    NodeKind k = kind("import.3dm", "Import 3DM", "Import");
    k.mainThread = true;
    k.inputs = {in("File", Type::Text, text("")), in("Layer", Type::Text, text("*")), in("Name", Type::Text, text("*"))};
    k.outputs = {out("Geometry", Type::Geometry), out("Layers", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const auto doc = loadModel(words(a.in[0]), error);
        if (!doc) return false;
        for (const Object& o : doc->objects()) {
            if (!o.geometry || o.space != ON_nil_uuid) continue;
            const std::string path = layerPath(*doc, o.layer);
            if (!wildcard(words(a.in[1]), path) && !wildcard(words(a.in[1]), doc->layers()[size_t(o.layer)].name)) continue;
            if (!wildcard(words(a.in[2]), o.name)) continue;
            Value v = objectValue(*doc, o);
            // Not the file's object ids: they are not this model's.
            Attrs at = attrsOf(**v.asGeometry());
            at.uuid.reset();
            std::shared_ptr<ON_Geometry> c(static_cast<ON_Geometry*>((*v.asGeometry())->Duplicate()));
            stripAttrs(*c);
            toModelUnits(*c, *doc, a.ctx.model);
            putAttrs(*c, at);
            a.out[0].push_back(Value::geometry(c));
            a.out[1].push_back(Value::text(path));
        }
        if (a.out[0].empty()) a.warnings.push_back(tr("No objects in the file match."));
        return true;
    };
    return k;
}

NodeKind importContent()
{
    NodeKind k = kind("import.content", "Import Content", "Import");
    k.mainThread = true;
    k.inputs = {in("File", Type::Text, text(""))};
    k.outputs = {out("Objects", Type::Geometry), out("Layers", Type::Geometry), out("Linetypes", Type::Geometry), out("Hatch Patterns", Type::Geometry),
                 out("Styles", Type::Geometry), out("Blocks", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const auto doc = loadModel(words(a.in[0]), error);
        if (!doc) return false;
        for (const Object& o : doc->objects())
            if (o.geometry && o.space == ON_nil_uuid) {
                Value v = objectValue(*doc, o);
                Attrs at = attrsOf(**v.asGeometry());
                at.uuid.reset();
                std::shared_ptr<ON_Geometry> c(static_cast<ON_Geometry*>((*v.asGeometry())->Duplicate()));
                stripAttrs(*c);
                toModelUnits(*c, *doc, a.ctx.model);
                putAttrs(*c, at);
                a.out[0].push_back(Value::geometry(c));
            }
        for (int i = 0; i < int(doc->layers().size()); ++i) {
            const Layer& l = doc->layers()[size_t(i)];
            auto c = std::make_shared<ContentObject>();
            c->kind = "layer";
            c->fields["name"] = layerPath(*doc, i);
            c->fields["colour"] = model::colourText(l.color);
            c->fields["hidden"] = l.visible ? "0" : "1";
            c->fields["locked"] = l.locked ? "1" : "0";
            if (l.linetype >= 0 && l.linetype < int(doc->linetypes().size())) c->fields["linetype"] = utf8(doc->linetypes()[size_t(l.linetype)].Name());
            a.out[1].push_back(content(c));
        }
        auto payloadContent = [](const char* kind, const std::string& name, std::shared_ptr<const ON_Object> p) {
            auto c = std::make_shared<ContentObject>();
            c->kind = kind;
            c->fields["name"] = name;
            c->payload = std::move(p);
            return content(c);
        };
        for (const ON_Linetype& l : doc->linetypes()) a.out[2].push_back(payloadContent("linetype", utf8(l.Name()), std::make_shared<ON_Linetype>(l)));
        for (const ON_HatchPattern& p : doc->hatchPatterns())
            a.out[3].push_back(payloadContent("hatchpattern", utf8(p.Name()), std::make_shared<ON_HatchPattern>(p)));
        for (const auto& s : doc->dimStyles()) a.out[4].push_back(payloadContent("style", utf8(s->Name()), s));
        for (const BlockDefinition& b : doc->blocks()) {
            auto c = std::make_shared<ContentObject>();
            c->kind = "block";
            c->fields["name"] = b.name;
            c->fields["description"] = b.description;
            for (const BlockMember& m : b.members)
                if (m.object.geometry) {
                    Object o = m.object;
                    o.uuid = ON_nil_uuid;
                    Value v = objectValue(*doc, o);
                    Attrs at = attrsOf(**v.asGeometry());
                    at.uuid.reset();
                    std::shared_ptr<ON_Geometry> g(static_cast<ON_Geometry*>((*v.asGeometry())->Duplicate()));
                    stripAttrs(*g);
                    putAttrs(*g, at);
                    c->members.push_back(g);
                }
            a.out[5].push_back(content(c));
        }
        return true;
    };
    return k;
}

NodeKind importImage()
{
    NodeKind k = kind("import.image", "Import Image", "Import");
    k.mainThread = true;
    k.inputs = {in("File", Type::Text, text("")), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Width", Type::Number, num(100)),
                in("X Samples", Type::Integer, integer(40)), in("Y Samples", Type::Integer, integer(0))};
    k.outputs = {out("Mesh", Type::Geometry), out("Points", Type::Geometry), out("Colours", Type::Text), out("Width", Type::Integer), out("Height", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        const auto img = special::loadImage(words(a.in[0]), error);
        if (!img) return false;
        const ON_Plane pl = planeOf(a.in[1]);
        const double width = number(a.in[2]);
        if (!(width > 0)) return error = tr("Width must be more than 0."), false;
        const long long nx = integerOf(a.in[3]);
        long long ny = integerOf(a.in[4]);
        if (nx < 2 || nx > 2000) return error = tr("X Samples: 2 to 2000."), false;
        if (ny <= 0) ny = std::max(2LL, (long long)std::llround(double(nx) * img->height / img->width));
        if (ny < 2 || ny > 2000) return error = tr("Y Samples: 2 to 2000 (0: keep the picture's shape)."), false;
        const double height = width * img->height / img->width;
        auto mesh = std::make_unique<ON_Mesh>(int((nx - 1) * (ny - 1)), int(nx * ny), false, false);
        for (long long j = 0; j < ny; ++j)
            for (long long i = 0; i < nx; ++i) {
                const double u = double(i) / double(nx - 1), v = double(j) / double(ny - 1);
                const int px = std::clamp(int(u * img->width), 0, img->width - 1), py = std::clamp(int((1 - v) * img->height), 0, img->height - 1);
                const unsigned c = img->argb[size_t(py) * size_t(img->width) + size_t(px)];
                const ON_3dPoint p = pl.PointAt(u * width, v * height);
                mesh->m_V.Append(ON_3fPoint(p));
                const ON_Color col(int((c >> 16) & 255), int((c >> 8) & 255), int(c & 255));
                mesh->m_C.Append(col);
                auto pt = std::make_unique<ON_Point>(p);
                Attrs at;
                at.colour = col;
                putAttrs(*pt, at);
                a.out[1].push_back(geometry(std::move(pt)));
                a.out[2].push_back(Value::text(model::colourText(col)));
            }
        for (long long j = 0; j + 1 < ny; ++j)
            for (long long i = 0; i + 1 < nx; ++i)
                mesh->SetQuad(mesh->FaceCount(), int(j * nx + i), int(j * nx + i + 1), int((j + 1) * nx + i + 1), int((j + 1) * nx + i));
        mesh->ComputeVertexNormals();
        a.out[0].push_back(geometry(std::move(mesh)));
        a.out[3].push_back(Value::integer(img->width));
        a.out[4].push_back(Value::integer(img->height));
        return true;
    };
    return k;
}

std::vector<std::string> fileLines(const std::string& path, std::string& error, bool& ok)
{
    std::ifstream f(std::filesystem::path(path), std::ios::binary);
    std::vector<std::string> lines;
    ok = !path.empty() && bool(f);
    if (!ok) {
        error = path.empty() ? tr("Choose a file first.") : tr("Cannot read %1.", path);
        return lines;
    }
    std::string line;
    bool first = true;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first && line.size() >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF) line.erase(0, 3);
        first = false;
        lines.push_back(line);
    }
    return lines;
}

NodeKind importCoordinates()
{
    NodeKind k = kind("import.coords", "Import Coordinates", "Import");
    k.inputs = {in("File", Type::Text, text("")), in("Separator", Type::Text, text(",")), in("Comment", Type::Text, text("#")),
                in("X Index", Type::Integer, integer(0)), in("Y Index", Type::Integer, integer(1)), in("Z Index", Type::Integer, integer(2))};
    k.outputs = {out("Points", Type::Point)};
    k.run = [](RunArgs& a, std::string& error) {
        bool ok = false;
        const auto lines = fileLines(words(a.in[0]), error, ok);
        if (!ok) return false;
        std::string sep = words(a.in[1]);
        if (sep == "\\t" || sep == "tab") sep = "\t";
        const std::string comment = words(a.in[2]);
        const long long ix = integerOf(a.in[3]), iy = integerOf(a.in[4]), iz = integerOf(a.in[5]);
        int skipped = 0;
        for (const std::string& raw : lines) {
            std::string line = raw;
            if (!comment.empty())
                if (const size_t c = line.find(comment); c != std::string::npos) line.resize(c);
            std::vector<std::string> cells;
            if (sep.empty() || sep == " ") {
                std::stringstream ss(line);
                std::string c;
                while (ss >> c) cells.push_back(c);
            } else {
                size_t at = 0;
                while (true) {
                    const size_t s = line.find(sep, at);
                    cells.push_back(line.substr(at, s == std::string::npos ? std::string::npos : s - at));
                    if (s == std::string::npos) break;
                    at = s + sep.size();
                }
            }
            if (cells.size() == 1 && cells[0].find_first_not_of(" \t") == std::string::npos) continue;  // an empty line
            auto cell = [&](long long i) -> std::optional<double> {
                if (i < 0) return 0.0;
                if (size_t(i) >= cells.size()) return std::nullopt;
                return readNumber(cells[size_t(i)]);
            };
            const auto x = cell(ix), y = cell(iy);
            auto z = cell(iz);
            if (!z && size_t(iz) >= cells.size()) z = 0.0;  // x,y lines: z = 0
            if (!x || !y || !z) {
                ++skipped;
                continue;
            }
            a.out[0].push_back(Value::point(ON_3dPoint(*x, *y, *z)));
        }
        if (skipped) a.warnings.push_back(tr("%1 lines are not coordinates: left out.", skipped));
        return true;
    };
    return k;
}

// ---- shapefiles

double le64d(const unsigned char* p)
{
    double d;
    std::memcpy(&d, p, 8);  // little-endian on the machines DNURBS runs on
    return d;
}
unsigned le32(const unsigned char* p) { return unsigned(p[0]) | unsigned(p[1]) << 8 | unsigned(p[2]) << 16 | unsigned(p[3]) << 24; }
unsigned be32(const unsigned char* p) { return unsigned(p[0]) << 24 | unsigned(p[1]) << 16 | unsigned(p[2]) << 8 | p[3]; }

NodeKind importShp()
{
    NodeKind k = kind("import.shp", "Import SHP", "Import");
    k.inputs = {in("File", Type::Text, text(""))};
    k.outputs = {out("Points", Type::Point), out("Curves", Type::Geometry), out("Regions", Type::Geometry), out("Records", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string path = words(a.in[0]);
        std::ifstream f(std::filesystem::path(path), std::ios::binary);
        if (path.empty() || !f) return error = tr("Cannot read %1.", path), false;
        const std::vector<unsigned char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (d.size() < 100 || be32(&d[0]) != 9994) return error = tr("%1 is not a shapefile (.shp).", path), false;
        size_t at = 100;
        long long records = 0;
        int unknown = 0;
        while (at + 8 <= d.size()) {
            const size_t len = size_t(be32(&d[at + 4])) * 2;
            const size_t c = at + 8;
            at = c + len;
            if (at > d.size() || len < 4) break;
            ++records;
            const unsigned type = le32(&d[c]);
            const bool z = type == 11 || type == 13 || type == 15 || type == 18;
            if (type == 0) continue;  // null shape
            if (type == 1 || type == 11 || type == 21) {
                if (len < 20) continue;
                double zz = 0;
                if (type == 11 && len >= 28) zz = le64d(&d[c + 20]);
                a.out[0].push_back(Value::point(ON_3dPoint(le64d(&d[c + 4]), le64d(&d[c + 12]), zz)));
                continue;
            }
            if (type == 8 || type == 18 || type == 28) {
                if (len < 40) continue;
                const unsigned n = le32(&d[c + 36]);
                if (40 + size_t(n) * 16 > len) continue;
                const size_t zs = c + 40 + size_t(n) * 16 + 16;
                for (unsigned i = 0; i < n; ++i) {
                    const double zz = z && zs + size_t(i) * 8 + 8 <= at ? le64d(&d[zs + size_t(i) * 8]) : 0;
                    a.out[0].push_back(Value::point(ON_3dPoint(le64d(&d[c + 40 + i * 16]), le64d(&d[c + 48 + i * 16]), zz)));
                }
                continue;
            }
            if (type == 3 || type == 5 || type == 13 || type == 15 || type == 23 || type == 25) {
                if (len < 44) continue;
                const unsigned parts = le32(&d[c + 36]), n = le32(&d[c + 40]);
                const size_t pts = c + 44 + size_t(parts) * 4;
                if (44 + size_t(parts) * 4 + size_t(n) * 16 > len) continue;
                const size_t zs = pts + size_t(n) * 16 + 16;
                const bool polygon = type == 5 || type == 15 || type == 25;
                for (unsigned p = 0; p < parts; ++p) {
                    const unsigned from = le32(&d[c + 44 + p * 4]), to = p + 1 < parts ? le32(&d[c + 44 + (p + 1) * 4]) : n;
                    if (from >= to || to > n) continue;
                    ON_Polyline pl;
                    for (unsigned i = from; i < to; ++i) {
                        const double zz = z && zs + size_t(i) * 8 + 8 <= at ? le64d(&d[zs + size_t(i) * 8]) : 0;
                        pl.Append(ON_3dPoint(le64d(&d[pts + i * 16]), le64d(&d[pts + i * 16 + 8]), zz));
                    }
                    if (pl.Count() < 2) continue;
                    if (polygon && pl.Count() >= 3 && pl[0] != *pl.Last()) pl.Append(pl[0]);
                    a.out[polygon ? 2 : 1].push_back(geometry(std::make_unique<ON_PolylineCurve>(pl)));
                }
                continue;
            }
            ++unknown;
        }
        a.out[3].push_back(Value::integer(records));
        if (unknown) a.warnings.push_back(tr("%1 shapes of a kind not read (multipatch) were left out.", unknown));
        return true;
    };
    return k;
}

// ---- Protein Data Bank

NodeKind importPdb()
{
    NodeKind k = kind("import.pdb", "Import PDB", "Import");
    k.inputs = {in("File", Type::Text, text(""))};
    k.outputs = {out("Atoms", Type::Point), out("Elements", Type::Text), out("Residues", Type::Text), out("Chains", Type::Text), out("Bonds", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        bool ok = false;
        const auto lines = fileLines(words(a.in[0]), error, ok);
        if (!ok) return false;
        std::vector<ON_3dPoint> pts;
        std::vector<std::string> elements;
        std::map<long, size_t> serials;
        std::vector<std::pair<size_t, size_t>> bonds;
        auto field = [](const std::string& l, size_t from, size_t n) {
            std::string s = from < l.size() ? l.substr(from, n) : std::string();
            while (!s.empty() && s.back() == ' ') s.pop_back();
            while (!s.empty() && s[0] == ' ') s.erase(0, 1);
            return s;
        };
        for (const std::string& l : lines) {
            const std::string rec = field(l, 0, 6);
            if (rec == "ATOM" || rec == "HETATM") {
                const auto x = readNumber(field(l, 30, 8)), y = readNumber(field(l, 38, 8)), z = readNumber(field(l, 46, 8));
                if (!x || !y || !z) continue;
                std::string el = field(l, 76, 2);
                if (el.empty()) {  // older files: the element from the atom's name
                    const std::string name = field(l, 12, 4);
                    for (char c : name)
                        if (std::isalpha(static_cast<unsigned char>(c))) {
                            el = std::string(1, c);
                            break;
                        }
                }
                serials[std::strtol(field(l, 6, 5).c_str(), nullptr, 10)] = pts.size();
                pts.emplace_back(*x, *y, *z);
                elements.push_back(el);
                a.out[0].push_back(Value::point(pts.back()));
                a.out[1].push_back(Value::text(el));
                a.out[2].push_back(Value::text(field(l, 17, 3) + " " + field(l, 22, 4)));
                a.out[3].push_back(Value::text(field(l, 21, 1)));
            } else if (rec == "CONECT") {
                const long from = std::strtol(field(l, 6, 5).c_str(), nullptr, 10);
                for (size_t c = 11; c + 5 <= std::max<size_t>(l.size(), 11) && c <= 26; c += 5) {
                    const long to = std::strtol(field(l, c, 5).c_str(), nullptr, 10);
                    const auto fa = serials.find(from), fb = serials.find(to);
                    if (to > from && fa != serials.end() && fb != serials.end()) bonds.emplace_back(fa->second, fb->second);
                }
            }
        }
        if (pts.empty()) return error = tr("%1 has no atoms.", words(a.in[0])), false;
        if (bonds.empty() && pts.size() <= 20000) {
            // No bond records: atoms nearer than about a covalent bond (1.9, or 1.2 with hydrogen) are joined.
            std::map<std::tuple<long, long, long>, std::vector<size_t>> grid;
            auto cell = [](const ON_3dPoint& p) { return std::make_tuple(long(std::floor(p.x / 2)), long(std::floor(p.y / 2)), long(std::floor(p.z / 2))); };
            for (size_t i = 0; i < pts.size(); ++i) grid[cell(pts[i])].push_back(i);
            for (size_t i = 0; i < pts.size(); ++i) {
                const auto [cx, cy, cz] = cell(pts[i]);
                for (long dx = -1; dx <= 1; ++dx)
                    for (long dy = -1; dy <= 1; ++dy)
                        for (long dz = -1; dz <= 1; ++dz) {
                            const auto it = grid.find({cx + dx, cy + dy, cz + dz});
                            if (it == grid.end()) continue;
                            for (size_t j : it->second) {
                                if (j <= i) continue;
                                const bool h = elements[i] == "H" || elements[j] == "H";
                                if (pts[i].DistanceTo(pts[j]) < (h ? 1.2 : 1.9)) bonds.emplace_back(i, j);
                            }
                        }
            }
        }
        for (const auto& [i, j] : bonds) a.out[4].push_back(geometry(std::make_unique<ON_LineCurve>(pts[i], pts[j])));
        return true;
    };
    return k;
}

NodeKind readFile()
{
    NodeKind k = kind("import.readfile", "Read File", "Import");
    k.inputs = {in("File", Type::Text, text(""))};
    k.outputs = {out("Lines", Type::Text), out("Content", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        bool ok = false;
        const auto lines = fileLines(words(a.in[0]), error, ok);
        if (!ok) return false;
        std::string all;
        for (const std::string& l : lines) {
            a.out[0].push_back(Value::text(l));
            all += (all.empty() ? "" : "\n") + l;
        }
        a.out[1].push_back(Value::text(all));
        return true;
    };
    return k;
}

NodeKind objectDetails()
{
    NodeKind k = kind("import.details", "Object Details", "Import");
    k.mainThread = k.readsModel = true;
    k.inputs = {in("Object", Type::Geometry)};
    k.outputs = {out("Referenced", Type::Boolean), out("Available", Type::Boolean), out("Name", Type::Text), out("Layer", Type::Text),
                 out("Colour", Type::Text), out("ID", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("This node takes geometry."), false;
        const Attrs at = attrsOf(*g);
        const Object* o = a.ctx.model ? sourceObject(*a.ctx.model, *g) : nullptr;
        a.out[0].push_back(Value::boolean(at.uuid.has_value()));
        a.out[1].push_back(Value::boolean(o != nullptr));
        a.out[2].push_back(Value::text(o ? o->name : at.name.value_or("")));
        a.out[3].push_back(Value::text(o ? layerPath(*a.ctx.model, o->layer) : at.layer.value_or("")));
        a.out[4].push_back(Value::text(o ? model::colourText(a.ctx.model->displayColor(*o)) : at.colour ? model::colourText(*at.colour) : ""));
        a.out[5].push_back(Value::text(at.uuid.value_or("")));
        return true;
    };
    return k;
}

const bool kDescribed = [] {
    const std::pair<const char*, const char*> d[] = {
        {"import.3dm", QT_TRANSLATE_NOOP("DNURBS", "A 3dm file's objects by layer and name, with their attributes")},
        {"import.content", QT_TRANSLATE_NOOP("DNURBS", "A 3dm file's objects, layers, linetypes, hatch patterns, styles and blocks")},
        {"import.image", QT_TRANSLATE_NOOP("DNURBS", "A picture as a coloured mesh and coloured points on a plane")},
        {"import.coords", QT_TRANSLATE_NOOP("DNURBS", "Points from a text or CSV file, a line each, by column")},
        {"import.shp", QT_TRANSLATE_NOOP("DNURBS", "The points, polylines and polygons of a GIS shapefile (.shp)")},
        {"import.pdb", QT_TRANSLATE_NOOP("DNURBS", "The atoms and bonds of a Protein Data Bank file (.pdb)")},
        {"import.readfile", QT_TRANSLATE_NOOP("DNURBS", "A text file's lines")},
        {"import.details", QT_TRANSLATE_NOOP("DNURBS", "Whether an object came from the model and is still there, its name, layer, colour and ID")},
    };
    for (const auto& [key, text] : d) addKindDescription(key, text);
    return true;
}();

[[maybe_unused]] const bool kImportAdded = addKindSource([] {
    return std::vector<NodeKind>{import3dm(), importContent(), importImage(), importCoordinates(), importShp(), importPdb(), readFile(), objectDetails()};
});

}  // namespace

}  // namespace dn::nodes::kindlib
