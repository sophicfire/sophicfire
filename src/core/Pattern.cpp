// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63A: pattern pieces and seams (core/Pattern.h).
#include "core/Pattern.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

#include "core/CurveMath.h"
#include "core/History.h"  // the step-end hook
#include "core/NamedItems.h"  // document text (DNURBS.Cloth)
#include "core/Tr.h"

namespace dn {

namespace {

// ---- small helpers ----------------------------------------------------------------------------------------------------

std::string lowered(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string num(double v, int digits = 4)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*g", digits, std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

std::string uuidText(const ON_UUID& u)
{
    char b[64];
    ON_UuidToString(u, b);
    return b;
}

std::string hexColor(const ON_Color& c)
{
    char b[16];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return b;
}

ON_Color colorFromHex(const std::string& hex, const ON_Color& fallback)
{
    std::string h = hex;
    if (!h.empty() && h[0] == '#') h.erase(0, 1);
    if (h.size() == 3) h = std::string{h[0], h[0], h[1], h[1], h[2], h[2]};
    if (h.size() != 6) return fallback;
    char* end = nullptr;
    const unsigned long v = std::strtoul(h.c_str(), &end, 16);
    if (end != h.c_str() + 6) return fallback;
    return ON_Color(int((v >> 16) & 0xFF), int((v >> 8) & 0xFF), int(v & 0xFF));
}

const ON_Curve* curveOf(const Object& o) { return o.geometry ? ON_Curve::Cast(o.geometry.get()) : nullptr; }

bool samePlane(const ON_Plane& a, const ON_Plane& b, double tol)
{
    if (!a.IsValid() || !b.IsValid()) return a.IsValid() == b.IsValid();
    return a.origin.DistanceTo(b.origin) <= tol && (a.xaxis - b.xaxis).Length() <= 1e-9 && (a.yaxis - b.yaxis).Length() <= 1e-9;
}

// One undo step of its own when none is open; a failed one taken back.
template <class F>
bool inStep(Document& doc, const char* name, F f)
{
    const bool own = !doc.recording();
    if (own) doc.beginUndo(name);
    const bool ok = f();
    if (own) {
        if (ok) doc.endUndo();
        else doc.cancelUndo();
    }
    return ok;
}

// ---- a piece's curve, measured by arc length ---------------------------------------------------------------------------

struct PieceGeom {
    const ON_Curve* c = nullptr;
    double L = 0;
    ArcLengthTable table;
    ON_Interval dom;
    ON_Plane frame;
    ON_3dPoint bmin = ON_3dPoint::Origin;
    ON_3dVector bsize = ON_3dVector(1, 1, 1);

    PieceGeom(const ON_Curve& curve, const ON_Plane& f) : c(&curve), frame(f.IsValid() ? f : ON_Plane::World_xy)
    {
        dom = curve.Domain();
        L = arcLength(curve, dom.Min(), dom.Max());
        table = arcLengthTable(curve);
        ON_BoundingBox b;
        for (int i = 0; i <= 256; ++i) b.Set(local(curve.PointAt(dom.ParameterAt(i / 256.0))), b.IsValid());
        if (b.IsValid()) {
            bmin = b.m_min;
            bsize = b.m_max - b.m_min;
        }
        for (int k = 0; k < 3; ++k)
            if (!(bsize[k] > 1e-9 * std::max(1.0, L))) bsize[k] = 1;
    }
    ON_3dPoint local(const ON_3dPoint& p) const
    {
        const ON_3dVector d = p - frame.origin;
        return ON_3dPoint(d * frame.xaxis, d * frame.yaxis, d * frame.zaxis);
    }
    ON_3dPoint world(const ON_3dPoint& l) const { return frame.origin + l.x * frame.xaxis + l.y * frame.yaxis + l.z * frame.zaxis; }
    ON_3dPoint norm(const ON_3dPoint& p) const
    {
        const ON_3dPoint l = local(p);
        return ON_3dPoint((l.x - bmin.x) / bsize.x, (l.y - bmin.y) / bsize.y, (l.z - bmin.z) / bsize.z);
    }
    ON_3dPoint fromNorm(const ON_3dPoint& n) const
    {
        return world(ON_3dPoint(bmin.x + n.x * bsize.x, bmin.y + n.y * bsize.y, bmin.z + n.z * bsize.z));
    }
    static double wrap(double f)
    {
        f = std::fmod(f, 1.0);
        if (f < 0) f += 1;
        return f;
    }
    double paramAt(double f) const
    {
        f = wrap(f);
        if (!(L > 0)) return dom.ParameterAt(f);
        const auto ts = parametersAtLengths(*c, table, {f * L});
        return ts.empty() ? dom.ParameterAt(f) : ts[0];
    }
    ON_3dPoint at(double f) const { return c->PointAt(paramAt(f)); }
    double fractionAt(double t) const { return L > 0 ? std::clamp(arcLength(*c, dom.Min(), t) / L, 0.0, 1.0) : 0; }
    // The corners: where the curve turns more than `degrees` (inside it, and over its seam when closed).
    std::vector<double> corners(double degrees) const
    {
        std::vector<double> out;
        const double cosTol = std::cos(degrees * ON_PI / 180.0);
        double t0 = dom.Min(), t = 0;
        int hint = 0;
        for (int guard = 0; guard < 10000; ++guard) {
            if (!c->GetNextDiscontinuity(ON::continuity::G1_continuous, t0, dom.Max(), &t, &hint, nullptr, cosTol)) break;
            if (!(t > t0)) break;
            if (t < dom.Max() - 1e-12 * std::max(1.0, dom.Length())) out.push_back(fractionAt(t));
            t0 = t;
        }
        if (c->IsClosed()) {
            ON_3dVector a = c->TangentAt(dom.Max()), b = c->TangentAt(dom.Min());
            // One-sided: just inside each end (a polyline's tangent at its end is its last span's).
            if (a.Unitize() && b.Unitize() && a * b < cosTol) out.push_back(0);
        }
        return out;
    }
};

// Segment `s`'s point at fraction f (0..1) of its own length.
double segFraction(const PatternSegment& s, double f) { return s.start + s.length * std::clamp(f, 0.0, 1.0); }

// The plane the piece lies in, its axes the piece frame's when that frame lies in it, centred on its box.
ON_Plane piecePlane(const ON_Curve& c, const ON_Plane& frame, double tol)
{
    ON_Plane pl;
    if (!c.IsPlanar(&pl, std::max(tol, 1e-6))) pl = frame;
    ON_BoundingBox b = c.BoundingBox();
    ON_Plane out = frame;
    if (std::abs(pl.zaxis * frame.zaxis) < 1 - 1e-6) {
        out = pl;
        if (out.zaxis * frame.zaxis < 0) out.Flip();
    }
    out.origin = b.Center();
    out.UpdateEquation();
    return out;
}

// ---- JSON (only as much as WEINKLE's files and DNURBS.Cloth need) ------------------------------------------------------

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Json> a;
    std::vector<std::pair<std::string, Json>> o;
    const Json* get(const char* key) const
    {
        for (const auto& [k, v] : o)
            if (k == key) return &v;
        return nullptr;
    }
    double number(const char* key, double fallback) const
    {
        const Json* v = get(key);
        return v && v->type == Type::Number && std::isfinite(v->n) ? v->n : fallback;
    }
    std::string text(const char* key, const std::string& fallback = {}) const
    {
        const Json* v = get(key);
        return v && v->type == Type::String ? v->s : fallback;
    }
};

struct JsonReader {
    const std::string& t;
    size_t i = 0;
    std::string error;
    void space()
    {
        while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
    }
    bool fail(const char* w)
    {
        if (error.empty()) error = std::string(w) + " at character " + std::to_string(i);
        return false;
    }
    bool string(std::string& out)
    {
        if (i >= t.size() || t[i] != '"') return fail("a string expected");
        ++i;
        while (i < t.size() && t[i] != '"') {
            char c = t[i++];
            if (c == '\\' && i < t.size()) {
                const char e = t[i++];
                if (e == 'n') c = '\n';
                else if (e == 't') c = '\t';
                else if (e == 'u' && i + 4 <= t.size()) {
                    const unsigned cp = unsigned(std::strtoul(t.substr(i, 4).c_str(), nullptr, 16));
                    i += 4;
                    if (cp < 0x80) out += char(cp);
                    else if (cp < 0x800) out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
                    else out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
                    continue;
                } else c = e;
            }
            out += c;
        }
        if (i >= t.size()) return fail("an unfinished string");
        ++i;
        return true;
    }
    bool value(Json& v, int depth = 0)
    {
        if (depth > 64) return fail("too deep");
        space();
        if (i >= t.size()) return fail("a value expected");
        const char c = t[i];
        if (c == '{') {
            v.type = Json::Type::Object;
            ++i;
            space();
            if (i < t.size() && t[i] == '}') return ++i, true;
            for (;;) {
                space();
                std::string k;
                if (!string(k)) return false;
                space();
                if (i >= t.size() || t[i] != ':') return fail("':' expected");
                ++i;
                Json item;
                if (!value(item, depth + 1)) return false;
                v.o.emplace_back(std::move(k), std::move(item));
                space();
                if (i < t.size() && t[i] == ',') {
                    ++i;
                    continue;
                }
                if (i < t.size() && t[i] == '}') return ++i, true;
                return fail("',' or '}' expected");
            }
        }
        if (c == '[') {
            v.type = Json::Type::Array;
            ++i;
            space();
            if (i < t.size() && t[i] == ']') return ++i, true;
            for (;;) {
                Json item;
                if (!value(item, depth + 1)) return false;
                v.a.push_back(std::move(item));
                space();
                if (i < t.size() && t[i] == ',') {
                    ++i;
                    continue;
                }
                if (i < t.size() && t[i] == ']') return ++i, true;
                return fail("',' or ']' expected");
            }
        }
        if (c == '"') {
            v.type = Json::Type::String;
            return string(v.s);
        }
        if (t.compare(i, 4, "true") == 0) return v.type = Json::Type::Bool, v.b = true, i += 4, true;
        if (t.compare(i, 5, "false") == 0) return v.type = Json::Type::Bool, v.b = false, i += 5, true;
        if (t.compare(i, 4, "null") == 0) return v.type = Json::Type::Null, i += 4, true;
        char* end = nullptr;
        const double n = std::strtod(t.c_str() + i, &end);
        if (end == t.c_str() + i) return fail("a value expected");
        v.type = Json::Type::Number;
        v.n = n;
        i = size_t(end - t.c_str());
        return true;
    }
};

std::string jsonString(const std::string& s)
{
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        if (static_cast<unsigned char>(c) < 0x20) continue;
        o += c;
    }
    return o + "\"";
}

// WEINKLE's y up to our z up: (x, y, z) -> (x, -z, y).
ON_3dVector zUp(double x, double y, double z) { return ON_3dVector(x, -z, y); }

// ---- the step-end hook: segments follow an edited curve, the proxy follows the piece, the placement the proxy ------------

void followPieces(Document& doc)
{
    std::vector<ObjectId> pieces;
    std::set<std::string> pieceUuids;
    for (const Object& o : doc.objects())
        if (o.pattern) pieces.push_back(o.id), pieceUuids.insert(uuidText(o.uuid));
    // A proxy whose piece is gone goes with it.
    std::vector<ObjectId> orphans;
    for (const Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == kProxyKey && !pieceUuids.count(v)) orphans.push_back(o.id);
    for (ObjectId id : orphans) doc.remove(id);
    const double tol = doc.absoluteTolerance();
    for (ObjectId id : pieces) {
        const Object* o = doc.find(id);
        if (!o || !o->pattern) continue;
        const PatternPiece& p = *o->pattern;
        const Object* proxy = proxyOf(doc, *o);
        const bool moved = p.followed != o->geometry;
        const bool placed = proxy && !samePlane(proxy->frame, p.placement, tol * 1e-3);
        if (!moved && !placed) continue;
        auto next = std::make_shared<PatternPiece>(p);
        next->followed = o->geometry;
        if (moved) {
            const ON_Curve* c = curveOf(*o);
            if (c && isPatternCurve(*c, tol)) {
                std::vector<std::string> lost;
                int nextId = p.nextSegment;
                next->segments = followSegments(*c, o->frame, p, nextId, &lost);
                next->nextSegment = nextId;
                for (const std::string& l : lost) {
                    next->gone.push_back(p.name + "." + l);
                    stepMessage(tr("Pattern piece %1: segment %2 could not be found again after the edit", p.name, l));
                }
                if (next->gone.size() > 16) next->gone.erase(next->gone.begin(), next->gone.end() - 16);
                if (proxy) {
                    const ON_Xform m = placementXform(doc, *o);
                    std::unique_ptr<ON_Geometry> g(c->Duplicate());
                    g->Transform(m);
                    doc.replace(proxy->id, *g);
                }
            }
        }
        if ((proxy = proxyOf(doc, *doc.find(id)))) next->placement = proxy->frame;
        doc.setObjectPattern(id, next);
    }
}

[[maybe_unused]] const bool kPatternHook = addStepEndHook([](Document& doc) { followPieces(doc); }, StepPass::Pattern);

// ---- 3dm user data ---------------------------------------------------------------------------------------------------

const ON_UUID kPatternApp = ON_UuidFromString("6b0f2c71-3c55-4d7e-9a43-1e5d2b8c4a01");  // DNURBS (as ObjectDesign)

bool wStr(ON_BinaryArchive& a, const std::string& s) { return a.WriteString(ON_String(s.c_str())); }
bool rStr(ON_BinaryArchive& a, std::string& out)
{
    ON_String s;
    if (!a.ReadString(s)) return false;
    out = s.Array() ? s.Array() : "";
    return true;
}
bool wPlane(ON_BinaryArchive& a, const ON_Plane& p)
{
    const bool valid = p.IsValid();
    bool ok = a.WriteBool(valid);
    if (valid) ok = ok && a.WritePoint(p.origin) && a.WriteVector(p.xaxis) && a.WriteVector(p.yaxis);
    return ok;
}
bool rPlane(ON_BinaryArchive& a, ON_Plane& p)
{
    bool valid = false;
    if (!a.ReadBool(&valid)) return false;
    p = ON_Plane::UnsetPlane;
    if (!valid) return true;
    ON_3dPoint o;
    ON_3dVector x, y;
    if (!a.ReadPoint(o) || !a.ReadVector(x) || !a.ReadVector(y)) return false;
    p = ON_Plane(o, x, y);
    return true;
}
bool wSide(ON_BinaryArchive& a, const SeamSide& s) { return a.WriteUuid(s.piece) && a.WriteInt(s.segment); }
bool rSide(ON_BinaryArchive& a, SeamSide& s) { return a.ReadUuid(s.piece) && a.ReadInt(&s.segment); }

class PatternData : public ON_UserData {
    ON_OBJECT_DECLARE(PatternData);

public:
    PatternData()
    {
        m_userdata_uuid = PatternData::m_PatternData_class_rtti.Uuid();
        m_application_uuid = kPatternApp;
        m_userdata_copycount = 1;
    }
    PatternData(const PatternData& o) : ON_UserData(o), piece(o.piece) {}
    PatternData& operator=(const PatternData& o)
    {
        if (this != &o) ON_UserData::operator=(o), piece = o.piece;
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire pattern piece (card 63A)";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        // 1.1 (card 68A): the fabric at the end.
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 1)) return false;
        const PatternPiece& p = piece;
        bool ok = wStr(a, p.name) && a.WriteBool(p.rigid) && a.WriteDouble(p.shrink) && a.WriteDouble(p.force) && a.WriteColor(p.color) &&
                  a.WriteDouble(p.thickness) && a.WriteBool(p.grain.has_value()) && a.WriteDouble(p.grain.value_or(0)) &&
                  a.WriteBool(p.autoCorners) && a.WriteDouble(p.cornerDegrees);
        ok = ok && a.WriteInt(int(p.cuts.size()));
        for (const ON_3dPoint& c : p.cuts) ok = ok && a.WritePoint(c);
        ok = ok && a.WriteInt(int(p.segments.size()));
        for (const PatternSegment& s : p.segments)
            ok = ok && a.WriteInt(s.id) && wStr(a, s.name) && a.WriteDouble(s.start) && a.WriteDouble(s.length) && a.WritePoint(s.from) &&
                 a.WritePoint(s.mid) && a.WritePoint(s.to);
        ok = ok && a.WriteInt(p.nextSegment) && a.WriteInt(int(p.gone.size()));
        for (const std::string& g : p.gone) ok = ok && wStr(a, g);
        ok = ok && a.WriteUuid(p.proxy) && wPlane(a, p.placement);
        ok = ok && a.WriteInt(int(p.seams.size()));
        for (const PatternSeam& s : p.seams) {
            ok = ok && wStr(a, s.name) && wSide(a, s.a) && a.WriteInt(int(s.b.size()));
            for (const SeamSide& b : s.b) ok = ok && wSide(a, b);
            ok = ok && a.WriteBool(s.reversed) && a.WriteDouble(s.strength) && wStr(a, s.kind) && wStr(a, s.source);
        }
        ok = ok && a.WriteInt(int(p.pins.size()));
        for (const PatternPin& pin : p.pins) ok = ok && wStr(a, pin.name) && a.WriteInt(pin.particle) && a.WritePoint(pin.target) && wStr(a, pin.source);
        ok = ok && wStr(a, p.source);
        ok = ok && wStr(a, p.fabric);
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        bool ok = major == 1;
        PatternPiece p;
        bool hasGrain = false;
        double grain = 0;
        int n = 0;
        ok = ok && rStr(a, p.name) && a.ReadBool(&p.rigid) && a.ReadDouble(&p.shrink) && a.ReadDouble(&p.force) && a.ReadColor(p.color) &&
             a.ReadDouble(&p.thickness) && a.ReadBool(&hasGrain) && a.ReadDouble(&grain) && a.ReadBool(&p.autoCorners) && a.ReadDouble(&p.cornerDegrees);
        if (hasGrain) p.grain = grain;
        ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
        for (int k = 0; ok && k < n; ++k) {
            ON_3dPoint c;
            ok = a.ReadPoint(c);
            p.cuts.push_back(c);
        }
        ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
        for (int k = 0; ok && k < n; ++k) {
            PatternSegment s;
            ok = a.ReadInt(&s.id) && rStr(a, s.name) && a.ReadDouble(&s.start) && a.ReadDouble(&s.length) && a.ReadPoint(s.from) && a.ReadPoint(s.mid) &&
                 a.ReadPoint(s.to);
            p.segments.push_back(std::move(s));
        }
        ok = ok && a.ReadInt(&p.nextSegment) && a.ReadInt(&n) && n >= 0 && n < 100000;
        for (int k = 0; ok && k < n; ++k) {
            std::string g;
            ok = rStr(a, g);
            p.gone.push_back(g);
        }
        ok = ok && a.ReadUuid(p.proxy) && rPlane(a, p.placement);
        ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
        for (int k = 0; ok && k < n; ++k) {
            PatternSeam s;
            int nb = 0;
            ok = rStr(a, s.name) && rSide(a, s.a) && a.ReadInt(&nb) && nb >= 0 && nb < 10000;
            for (int j = 0; ok && j < nb; ++j) {
                SeamSide b;
                ok = rSide(a, b);
                s.b.push_back(b);
            }
            ok = ok && a.ReadBool(&s.reversed) && a.ReadDouble(&s.strength) && rStr(a, s.kind) && rStr(a, s.source);
            p.seams.push_back(std::move(s));
        }
        ok = ok && a.ReadInt(&n) && n >= 0 && n < 1000000;
        for (int k = 0; ok && k < n; ++k) {
            PatternPin pin;
            ok = rStr(a, pin.name) && a.ReadInt(&pin.particle) && a.ReadPoint(pin.target) && rStr(a, pin.source);
            p.pins.push_back(std::move(pin));
        }
        ok = ok && rStr(a, p.source);
        if (ok && minor >= 1) ok = rStr(a, p.fabric);
        if (ok) piece = std::move(p);
        return a.EndRead3dmChunk() && ok;
    }

    PatternPiece piece;
};

ON_OBJECT_IMPLEMENT(PatternData, ON_UserData, "a3c96f52-1e07-4b8d-9f6a-63a0c1d2e5b7");

}  // namespace

// ---- finding --------------------------------------------------------------------------------------------------------

const PatternPiece* pieceOf(const Object& o) { return o.pattern.get(); }

std::vector<const Object*> pieceObjects(const Document& doc)
{
    std::vector<const Object*> out;
    for (const Object& o : doc.objects())
        if (o.pattern) out.push_back(&o);
    // In the order they were made (undo can put an object back at the end of the list).
    std::sort(out.begin(), out.end(), [](const Object* a, const Object* b) { return a->id < b->id; });
    return out;
}

const Object* pieceNamed(const Document& doc, const std::string& name)
{
    for (const Object* o : pieceObjects(doc))
        if (o->pattern->name == name) return o;
    const std::string l = lowered(name);
    for (const Object* o : pieceObjects(doc))
        if (lowered(o->pattern->name) == l) return o;
    return nullptr;
}

const Object* pieceByUuid(const Document& doc, const ON_UUID& id)
{
    const Object* o = doc.findUuid(id);
    return o && o->pattern ? o : nullptr;
}

const Object* pieceOfProxy(const Document& doc, const Object& proxy)
{
    for (const auto& [k, v] : proxy.userStrings)
        if (k == kProxyKey) {
            const Object* p = pieceByUuid(doc, ON_UuidFromString(v.c_str()));
            return p && p->pattern->proxy == proxy.uuid ? p : nullptr;
        }
    return nullptr;
}

const Object* proxyOf(const Document& doc, const Object& piece)
{
    if (!piece.pattern || ON_UuidIsNil(piece.pattern->proxy)) return nullptr;
    const Object* p = doc.findUuid(piece.pattern->proxy);
    return p && p->geometry && ON_Curve::Cast(p->geometry.get()) ? p : nullptr;
}

const PatternSegment* segmentOf(const PatternPiece& p, int id)
{
    for (const PatternSegment& s : p.segments)
        if (s.id == id) return &s;
    return nullptr;
}

bool parseSegmentRef(const Document& doc, const std::string& ref, ObjectId& piece, int& segment, std::string* why)
{
    const size_t dot = ref.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= ref.size()) {
        if (why) *why = "\"" + ref + "\" is not a segment: write the piece's name, a dot and the segment's (\"前片.seg1\", \"前片.领口\").";
        return false;
    }
    const std::string pn = ref.substr(0, dot), sn = ref.substr(dot + 1);
    const Object* o = pieceNamed(doc, pn);
    if (!o) {
        if (why) {
            std::string names;
            for (const Object* p : pieceObjects(doc)) names += (names.empty() ? "" : ", ") + p->pattern->name;
            *why = "No pattern piece \"" + pn + "\"" + (names.empty() ? " (there are none: Pattern marks curves as pieces)." : " (pieces: " + names + ").");
        }
        return false;
    }
    const PatternPiece& p = *o->pattern;
    const PatternSegment* found = nullptr;
    for (const PatternSegment& s : p.segments)
        if (s.name == sn) found = &s;
    if (!found)
        for (const PatternSegment& s : p.segments)
            if (lowered(s.name) == lowered(sn)) found = &s;
    if (!found && !sn.empty() && std::all_of(sn.begin(), sn.end(), [](char c) { return c >= '0' && c <= '9'; }))
        found = segmentOf(p, std::atoi(sn.c_str()));
    if (!found) {
        if (why) {
            std::string names;
            for (const PatternSegment& s : p.segments) names += (names.empty() ? "" : ", ") + s.name;
            std::string goneNote;
            for (const std::string& g : p.gone)
                if (g == p.name + "." + sn) goneNote = " It was lost when the curve was edited.";
            *why = "Piece \"" + p.name + "\" has no segment \"" + sn + "\" (its segments: " + names + ")." + goneNote;
        }
        return false;
    }
    piece = o->id;
    segment = found->id;
    return true;
}

std::string segmentRefName(const Document& doc, const SeamSide& s)
{
    const Object* o = pieceByUuid(doc, s.piece);
    if (!o) return "?";
    const PatternSegment* seg = segmentOf(*o->pattern, s.segment);
    return o->pattern->name + "." + (seg ? seg->name : "?" + std::to_string(s.segment));
}

std::vector<SeamAt> allSeams(const Document& doc)
{
    std::vector<SeamAt> out;
    for (const Object* o : pieceObjects(doc))
        for (const PatternSeam& s : o->pattern->seams) out.push_back({o->id, &s});
    return out;
}

std::optional<SeamAt> seamNamed(const Document& doc, const std::string& name)
{
    for (const SeamAt& s : allSeams(doc))
        if (s.seam->name == name || lowered(s.seam->name) == lowered(name)) return s;
    return std::nullopt;
}

namespace {
int layerNamed(const Document& doc, const char* name)
{
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].name == name && doc.layers()[i].parent < 0) return int(i);
    return -1;
}
int makeLayer(Document& doc, const char* name, ON_Color color, bool make)
{
    const int i = layerNamed(doc, name);
    if (i >= 0 || !make) return i;
    Layer l;
    l.name = name;
    l.color = color;
    return doc.addLayer(l);
}
}  // namespace

int findPatternLayer(const Document& doc) { return layerNamed(doc, kPatternLayer); }
int findPlacementLayer(const Document& doc) { return layerNamed(doc, kPlacementLayer); }
int patternLayer(Document& doc, bool make) { return makeLayer(doc, kPatternLayer, ON_Color(70, 90, 130), make); }
int placementLayer(Document& doc, bool make) { return makeLayer(doc, kPlacementLayer, ON_Color(120, 120, 120), make); }

// ---- geometry -------------------------------------------------------------------------------------------------------

bool isPatternCurve(const ON_Geometry& g, double tol, std::string* why)
{
    const ON_Curve* c = ON_Curve::Cast(&g);
    if (!c) {
        if (why) *why = "not a curve";
        return false;
    }
    if (!c->IsClosed()) {
        if (why) *why = "not closed (a pattern piece is a closed curve)";
        return false;
    }
    if (!c->IsPlanar(nullptr, std::max(tol, 1e-6))) {
        if (why) *why = "not planar (a pattern piece lies flat)";
        return false;
    }
    return true;
}

std::vector<PatternSegment> followSegments(const ON_Curve& c, const ON_Plane& frame, const PatternPiece& old, int& nextId, std::vector<std::string>* lost)
{
    PieceGeom g(c, frame);
    std::vector<double> bounds;
    if (old.autoCorners)
        for (double f : g.corners(old.cornerDegrees)) bounds.push_back(f);
    for (const ON_3dPoint& n : old.cuts) bounds.push_back(g.fractionAt(closestParameter(c, g.fromNorm(n))));
    for (double& f : bounds)
        if (f >= 1 - 1e-9) f = 0;
    std::sort(bounds.begin(), bounds.end());
    const double eps = std::max(1e-7, 1e-6 / std::max(g.L, 1e-9));
    std::vector<double> b;
    for (double f : bounds)
        if (b.empty() || f - b.back() > eps) b.push_back(f);
    if (b.size() > 1 && b.front() + 1 - b.back() <= eps) b.pop_back();
    std::vector<PatternSegment> cand;
    if (b.empty()) {
        PatternSegment s;
        s.start = 0, s.length = 1;
        cand.push_back(s);
    } else {
        for (size_t i = 0; i < b.size(); ++i) {
            PatternSegment s;
            s.start = b[i];
            s.length = i + 1 < b.size() ? b[i + 1] - b[i] : b[0] + 1 - b[i];
            cand.push_back(s);
        }
    }
    for (PatternSegment& s : cand) {
        s.from = g.norm(g.at(s.start));
        s.mid = g.norm(g.at(s.start + 0.5 * s.length));
        s.to = g.norm(g.at(s.start + s.length));
    }
    // Found again: the nearest old segment by where it lies in the piece's box (start, middle, end), greedily.
    struct Pair {
        double cost;
        size_t n, o;
    };
    std::vector<Pair> pairs;
    for (size_t i = 0; i < cand.size(); ++i)
        for (size_t k = 0; k < old.segments.size(); ++k) {
            const PatternSegment& o = old.segments[k];
            const double cost = cand[i].mid.DistanceTo(o.mid) + 0.5 * (cand[i].from.DistanceTo(o.from) + cand[i].to.DistanceTo(o.to));
            if (cost < 0.3) pairs.push_back({cost, i, k});
        }
    std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.cost < y.cost; });
    std::vector<bool> usedN(cand.size()), usedO(old.segments.size());
    for (const Pair& p : pairs) {
        if (usedN[p.n] || usedO[p.o]) continue;
        usedN[p.n] = usedO[p.o] = true;
        cand[p.n].id = old.segments[p.o].id;
        cand[p.n].name = old.segments[p.o].name;
    }
    for (size_t i = 0; i < cand.size(); ++i)
        if (!usedN[i]) {
            cand[i].id = nextId++;
            cand[i].name = "seg" + std::to_string(cand[i].id);
        }
    if (lost)
        for (size_t k = 0; k < old.segments.size(); ++k)
            if (!usedO[k]) lost->push_back(old.segments[k].name);
    return cand;
}

ON_Xform placementXform(const Document& doc, const Object& piece)
{
    ON_Xform m = ON_Xform::IdentityTransformation;
    const ON_Plane from = piece.frame.IsValid() ? piece.frame : ON_Plane::World_xy;
    if (const Object* proxy = proxyOf(doc, piece)) m.Rotation(from, proxy->frame);
    else if (piece.pattern && piece.pattern->placement.IsValid()) m.Rotation(from, piece.pattern->placement);
    return m;
}

std::vector<ON_3dPoint> segmentPoints(const Document& doc, const Object& piece, const PatternSegment& s, int n, bool placed)
{
    std::vector<ON_3dPoint> out;
    const ON_Curve* c = curveOf(piece);
    if (!c || n < 2) return out;
    PieceGeom g(*c, piece.frame);
    const ON_Xform m = placed ? placementXform(doc, piece) : ON_Xform::IdentityTransformation;
    for (int i = 0; i < n; ++i) {
        ON_3dPoint p = g.at(segFraction(s, double(i) / (n - 1)));
        if (placed) p.Transform(m);
        out.push_back(p);
    }
    return out;
}

double segmentLength(const Object& piece, const PatternSegment& s)
{
    const ON_Curve* c = curveOf(piece);
    if (!c) return 0;
    const ON_Interval d = c->Domain();
    return s.length * arcLength(*c, d.Min(), d.Max());
}

ON_3dPoint segmentPointAt(const Document& doc, const Object& piece, const PatternSegment& s, double f, bool placed)
{
    const ON_Curve* c = curveOf(piece);
    if (!c) return ON_3dPoint::UnsetPoint;
    PieceGeom g(*c, piece.frame);
    ON_3dPoint p = g.at(segFraction(s, f));
    if (placed) p.Transform(placementXform(doc, piece));
    return p;
}

double grainDegrees(const Object& piece)
{
    if (piece.pattern && piece.pattern->grain) return *piece.pattern->grain;
    const ON_Curve* c = curveOf(piece);
    if (!c) return 0;
    PieceGeom g(*c, piece.frame);
    return g.bsize.y > g.bsize.x * (1 + 1e-9) ? 90 : 0;
}

std::vector<SeamPair> seamPairs(const Document& doc, const PatternSeam& seam, int n, bool placed)
{
    std::vector<SeamPair> out;
    const Object* pa = pieceByUuid(doc, seam.a.piece);
    const PatternSegment* sa = pa ? segmentOf(*pa->pattern, seam.a.segment) : nullptr;
    if (!sa || seam.b.empty() || n < 2) return out;
    struct Part {
        const Object* o;
        const PatternSegment* s;
        double len;
    };
    std::vector<Part> chain;
    double total = 0;
    for (const SeamSide& side : seam.b) {
        const Object* pb = pieceByUuid(doc, side.piece);
        const PatternSegment* sb = pb ? segmentOf(*pb->pattern, side.segment) : nullptr;
        if (!sb) return {};
        chain.push_back({pb, sb, segmentLength(*pb, *sb)});
        total += chain.back().len;
    }
    if (!(total > 0)) return out;
    for (int i = 0; i < n; ++i) {
        SeamPair p;
        p.s = double(i) / (n - 1);
        p.a = segmentPointAt(doc, *pa, *sa, p.s, placed);
        double at = (seam.reversed ? 1 - p.s : p.s) * total;
        size_t k = 0;
        while (k + 1 < chain.size() && at > chain[k].len) at -= chain[k].len, ++k;
        p.bIndex = int(k);
        p.b = segmentPointAt(doc, *chain[k].o, *chain[k].s, chain[k].len > 0 ? at / chain[k].len : 0, placed);
        out.push_back(p);
    }
    return out;
}

SeamCheck checkSeam(const Document& doc, const PatternSeam& seam)
{
    SeamCheck r;
    const Object* pa = pieceByUuid(doc, seam.a.piece);
    const PatternSegment* sa = pa ? segmentOf(*pa->pattern, seam.a.segment) : nullptr;
    if (!sa) r.broken = true;
    else r.lengthA = segmentLength(*pa, *sa);
    std::string parts;
    for (const SeamSide& side : seam.b) {
        const Object* pb = pieceByUuid(doc, side.piece);
        const PatternSegment* sb = pb ? segmentOf(*pb->pattern, side.segment) : nullptr;
        if (!sb) {
            r.broken = true;
            continue;
        }
        const double l = segmentLength(*pb, *sb);
        r.lengthB += l;
        parts += (parts.empty() ? "" : " + ") + num(l);
    }
    if (seam.b.empty()) r.broken = true;
    if (r.broken) {
        r.words = "broken: a side's piece or segment is gone";
        return r;
    }
    r.difference = std::abs(r.lengthA - r.lengthB);
    const double longer = std::max(r.lengthA, r.lengthB);
    r.mismatch = r.difference > std::max(kSeamMismatch * longer, doc.absoluteTolerance());
    r.words = "A " + num(r.lengthA) + ", B " + (seam.b.size() > 1 ? parts + " = " : "") + num(r.lengthB);
    if (r.mismatch) r.words += "; differs by " + num(r.difference) + " (" + num(100 * r.difference / longer, 3) + "%)";
    return r;
}

// ---- changes ----------------------------------------------------------------------------------------------------------

namespace {

std::string uniquePieceName(const Document& doc, const std::string& want, ObjectId except)
{
    auto used = [&](const std::string& n) {
        for (const Object* o : pieceObjects(doc))
            if (o->id != except && lowered(o->pattern->name) == lowered(n)) return true;
        return false;
    };
    if (!want.empty() && !used(want)) return want;
    const std::string stem = want.empty() ? "Piece" : want;
    for (int i = want.empty() ? 1 : 2;; ++i)
        if (!used(stem + std::to_string(i))) return stem + std::to_string(i);
}

std::string nextSeamName(const Document& doc)
{
    int top = 0;
    for (const SeamAt& s : allSeams(doc))
        if (s.seam->name.rfind("seam", 0) == 0) top = std::max(top, std::atoi(s.seam->name.c_str() + 4));
    return "seam" + std::to_string(top + 1);
}

std::string nextPinName(const Document& doc)
{
    int top = 0;
    for (const Object* o : pieceObjects(doc))
        for (const PatternPin& p : o->pattern->pins)
            if (p.name.rfind("pin", 0) == 0) top = std::max(top, std::atoi(p.name.c_str() + 3));
    return "pin" + std::to_string(top + 1);
}

ON_Color pieceColor(int i)
{
    static const ON_Color c[] = {ON_Color(245, 245, 245), ON_Color(236, 214, 196), ON_Color(206, 222, 238), ON_Color(214, 232, 206),
                                 ON_Color(238, 220, 236), ON_Color(240, 232, 196)};
    return c[size_t(i) % (sizeof c / sizeof c[0])];
}

bool putPiece(Document& doc, ObjectId id, PatternPiece p)
{
    const Object* o = doc.find(id);
    if (!o) return false;
    p.followed = o->geometry;
    if (const Object* proxy = proxyOf(doc, *o)) p.placement = proxy->frame;
    doc.setObjectPattern(id, std::make_shared<PatternPiece>(std::move(p)));
    return true;
}

// A proxy made for the piece where `m` puts it (its frame the piece's frame moved by `m`).
ObjectId makeProxy(Document& doc, ObjectId piece, const ON_Xform& m)
{
    const Object* o = doc.find(piece);
    const ON_Curve* c = o ? curveOf(*o) : nullptr;
    if (!c) return 0;
    std::unique_ptr<ON_Geometry> g(c->Duplicate());
    g->Transform(m);
    const ON_Plane frame = transformedFrame(o->frame.IsValid() ? o->frame : ON_Plane::World_xy, m);
    const std::string name = o->pattern ? o->pattern->name : std::string();
    const ON_Color color = o->pattern ? o->pattern->color : ON_Color::UnsetColor;
    const ON_UUID pieceUuid = o->uuid;
    const ObjectId id = doc.add(*g, placementLayer(doc), &frame);
    if (!id) return 0;
    doc.setObjectUserStrings(id, {{kProxyKey, uuidText(pieceUuid)}});
    if (!name.empty()) doc.setObjectName(id, name + " 3D");
    (void)color;
    return id;
}

}  // namespace

bool makePiece(Document& doc, ObjectId id, const std::string& name, std::string* why, std::string* given)
{
    const Object* o = doc.find(id);
    if (!o) {
        if (why) *why = "No object " + std::to_string(id) + ".";
        return false;
    }
    if (pieceOfProxy(doc, *o)) {
        if (why) *why = "Object " + std::to_string(id) + " is the 3D placement of piece \"" + pieceOfProxy(doc, *o)->pattern->name + "\", not a curve of its own.";
        return false;
    }
    std::string w;
    if (!o->geometry || !isPatternCurve(*o->geometry, doc.absoluteTolerance(), &w)) {
        if (why) *why = "Object " + std::to_string(id) + " is " + w + ".";
        return false;
    }
    if (o->pattern) {  // already a piece: a new name
        if (name.empty()) {
            if (given) *given = o->pattern->name;
            return true;
        }
        return renamePiece(doc, id, name, why) && (given ? (*given = doc.find(id)->pattern->name, true) : true);
    }
    return inStep(doc, "Pattern", [&] {
        PatternPiece p;
        p.name = uniquePieceName(doc, name, id);
        p.color = pieceColor(int(pieceObjects(doc).size()));
        const Object* obj = doc.find(id);
        p.segments = followSegments(*curveOf(*obj), obj->frame, p, p.nextSegment);
        const int layer = patternLayer(doc);
        if (layer >= 0 && obj->layer != layer) doc.setObjectLayer(id, layer);
        doc.setObjectName(id, p.name);
        if (given) *given = p.name;
        // The piece first (the proxy names its piece's id), then its proxy where it lies.
        putPiece(doc, id, p);
        const ObjectId proxy = makeProxy(doc, id, ON_Xform::IdentityTransformation);
        if (proxy) {
            p.proxy = doc.find(proxy)->uuid;
            putPiece(doc, id, p);
        }
        return true;
    });
}

bool renamePiece(Document& doc, ObjectId piece, const std::string& name, std::string* why)
{
    const Object* o = doc.find(piece);
    if (!o || !o->pattern) {
        if (why) *why = "Not a pattern piece.";
        return false;
    }
    if (name.empty() || name.find('.') != std::string::npos) {
        if (why) *why = "A piece's name is not empty and has no dot (the dot parts a piece from its segment: 前片.seg1).";
        return false;
    }
    if (const Object* other = pieceNamed(doc, name); other && other->id != piece) {
        if (why) *why = "Another piece is named \"" + name + "\".";
        return false;
    }
    return inStep(doc, "Pattern", [&] {
        PatternPiece p = *o->pattern;
        p.name = name;
        doc.setObjectName(piece, name);
        if (const Object* proxy = proxyOf(doc, *doc.find(piece))) doc.setObjectName(proxy->id, name + " 3D");
        return putPiece(doc, piece, p);
    });
}

int segmentAt(const Document& doc, const Object& piece, const ON_3dPoint& at, bool* onProxy)
{
    const ON_Curve* c = curveOf(piece);
    if (!c || !piece.pattern || !at.IsValid()) return 0;
    const double t2 = closestParameter(*c, at);
    const double d2 = c->PointAt(t2).DistanceTo(at);
    ON_3dPoint back = at;
    ON_Xform inv = placementXform(doc, piece);
    inv.Invert();
    back.Transform(inv);
    const double t3 = closestParameter(*c, back);
    const double d3 = c->PointAt(t3).DistanceTo(back);
    const bool proxy = d3 < d2;
    if (onProxy) *onProxy = proxy;
    PieceGeom g(*c, piece.frame);
    const double f = g.fractionAt(proxy ? t3 : t2);
    for (const PatternSegment& s : piece.pattern->segments) {
        double rel = f - s.start;
        if (rel < 0) rel += 1;
        if (rel <= s.length + 1e-9) return s.id;
    }
    return piece.pattern->segments.empty() ? 0 : piece.pattern->segments.front().id;
}

bool splitSegment(Document& doc, ObjectId piece, const ON_3dPoint& at, std::string* why, std::string* made)
{
    const Object* o = doc.find(piece);
    const ON_Curve* c = o ? curveOf(*o) : nullptr;
    if (!c || !o->pattern) {
        if (why) *why = "Not a pattern piece.";
        return false;
    }
    // A point on the 3D placement is taken back to the piece.
    ON_3dPoint p = at;
    bool onProxy = false;
    segmentAt(doc, *o, at, &onProxy);
    if (onProxy) {
        ON_Xform inv = placementXform(doc, *o);
        inv.Invert();
        p.Transform(inv);
    }
    PieceGeom g(*c, o->frame);
    const double f = g.fractionAt(closestParameter(*c, p));
    const PatternPiece& old = *o->pattern;
    // The segment it falls in: split in two, the first part keeping its id and name.
    const PatternSegment* in = nullptr;
    for (const PatternSegment& s : old.segments) {
        double rel = f - s.start;
        if (rel < 0) rel += 1;
        if (rel <= s.length) in = &s;
    }
    if (!in) {
        if (why) *why = "The point is not on the piece.";
        return false;
    }
    double rel = f - in->start;
    if (rel < 0) rel += 1;
    const double minLen = std::max(doc.absoluteTolerance() * 10, 1e-4 * g.L) / std::max(g.L, 1e-12);
    if (rel < minLen || in->length - rel < minLen) {
        if (why) *why = "The point is at an end of segment " + in->name + " already.";
        return false;
    }
    PatternPiece next = old;
    next.cuts.push_back(g.norm(g.at(f)));
    // The old list told the split already, so following keeps the first part's name and gives the second a new one.
    PatternPiece guide = next;
    guide.segments.clear();
    for (const PatternSegment& s : old.segments) {
        if (&s != in) {
            guide.segments.push_back(s);
            continue;
        }
        PatternSegment first = s, second = s;
        first.length = rel;
        first.to = g.norm(g.at(s.start + rel));
        first.mid = g.norm(g.at(s.start + rel / 2));
        second.id = -1;  // new
        second.start = PieceGeom::wrap(s.start + rel);
        second.length = s.length - rel;
        second.from = first.to;
        second.mid = g.norm(g.at(second.start + second.length / 2));
        guide.segments.push_back(first);
        guide.segments.push_back(second);
    }
    int nextId = old.nextSegment;
    std::vector<PatternSegment> segs = followSegments(*c, o->frame, guide, nextId);
    for (PatternSegment& s : segs)
        if (s.id == -1) {
            s.id = nextId++;
            s.name = "seg" + std::to_string(s.id);
            if (made) *made = old.name + "." + s.name;
        }
    next.segments = std::move(segs);
    next.nextSegment = nextId;
    return inStep(doc, "PatternSegment", [&] { return putPiece(doc, piece, next); });
}

bool renameSegment(Document& doc, ObjectId piece, int segment, const std::string& name, std::string* why)
{
    const Object* o = doc.find(piece);
    if (!o || !o->pattern || !segmentOf(*o->pattern, segment)) {
        if (why) *why = "No such segment.";
        return false;
    }
    if (name.empty() || name.find('.') != std::string::npos || name.find(' ') != std::string::npos) {
        if (why) *why = "A segment's name is not empty and has no dot or space (领口, hem).";
        return false;
    }
    for (const PatternSegment& s : o->pattern->segments)
        if (s.id != segment && lowered(s.name) == lowered(name)) {
            if (why) *why = "Piece \"" + o->pattern->name + "\" has a segment named \"" + name + "\" already.";
            return false;
        }
    PatternPiece p = *o->pattern;
    for (PatternSegment& s : p.segments)
        if (s.id == segment) s.name = name;
    return inStep(doc, "PatternSegment", [&] { return putPiece(doc, piece, p); });
}

bool addSeam(Document& doc, const SeamSide& a, const std::vector<SeamSide>& b, const SeamOptions& opt, std::string* why, std::string* name)
{
    const Object* pa = pieceByUuid(doc, a.piece);
    if (!pa || !segmentOf(*pa->pattern, a.segment)) {
        if (why) *why = "The first side is not a segment of a pattern piece.";
        return false;
    }
    if (b.empty()) {
        if (why) *why = "Give the segment (or segments) to sew it to.";
        return false;
    }
    for (const SeamSide& s : b) {
        const Object* pb = pieceByUuid(doc, s.piece);
        if (!pb || !segmentOf(*pb->pattern, s.segment)) {
            if (why) *why = "A second side is not a segment of a pattern piece.";
            return false;
        }
        if (s == a) {
            if (why) *why = "A segment cannot be sewn to itself.";
            return false;
        }
    }
    std::string n = opt.name.empty() ? nextSeamName(doc) : opt.name;
    if (seamNamed(doc, n)) {
        if (why) *why = "There is a seam named \"" + n + "\" already.";
        return false;
    }
    PatternSeam s;
    s.name = n;
    s.a = a;
    s.b = b;
    s.reversed = opt.reversed;
    s.strength = std::clamp(opt.strength, 0.0, 1.0);
    s.kind = opt.kind.empty() ? "plain" : opt.kind;
    PatternPiece p = *pa->pattern;
    p.seams.push_back(s);
    const ObjectId id = pa->id;
    if (name) *name = n;
    return inStep(doc, "Seam", [&] { return putPiece(doc, id, p); });
}

bool editSeam(Document& doc, const std::string& name, const SeamEdit& e, std::string* why)
{
    const auto at = seamNamed(doc, name);
    if (!at) {
        if (why) {
            std::string names;
            for (const SeamAt& s : allSeams(doc)) names += (names.empty() ? "" : ", ") + s.seam->name;
            *why = "No seam \"" + name + "\"" + (names.empty() ? "." : " (seams: " + names + ").");
        }
        return false;
    }
    const Object* o = doc.find(at->piece);
    PatternPiece p = *o->pattern;
    for (size_t i = 0; i < p.seams.size(); ++i) {
        PatternSeam& s = p.seams[i];
        if (s.name != at->seam->name) continue;
        if (e.remove) {
            p.seams.erase(p.seams.begin() + long(i));
            break;
        }
        if (e.reversed) s.reversed = *e.reversed;
        if (e.strength) s.strength = std::clamp(*e.strength, 0.0, 1.0);
        if (e.kind) s.kind = e.kind->empty() ? "plain" : *e.kind;
        break;
    }
    const ObjectId id = at->piece;
    return inStep(doc, "Seam", [&] { return putPiece(doc, id, p); });
}

bool setPieceProperties(Document& doc, ObjectId piece, const std::function<void(PatternPiece&)>& change, std::string* why)
{
    const Object* o = doc.find(piece);
    if (!o || !o->pattern) {
        if (why) *why = "Not a pattern piece.";
        return false;
    }
    PatternPiece p = *o->pattern;
    change(p);
    p.name = o->pattern->name;
    p.shrink = std::clamp(p.shrink, 0.6, 1.4);
    p.force = std::clamp(p.force, -800.0, 800.0);
    p.thickness = std::max(0.0, p.thickness);
    if (p.grain) {
        double g = std::fmod(*p.grain, 360.0);
        if (g < 0) g += 360;
        p.grain = g;
    }
    const bool cornersChanged = p.autoCorners != o->pattern->autoCorners || p.cornerDegrees != o->pattern->cornerDegrees;
    return inStep(doc, "Pattern", [&] {
        if (cornersChanged) {
            int nextId = p.nextSegment;
            p.segments = followSegments(*curveOf(*o), o->frame, p, nextId);
            p.nextSegment = nextId;
        }
        return putPiece(doc, piece, p);
    });
}

bool addPin(Document& doc, ObjectId piece, const ON_3dPoint& target, std::string* why, std::string* name)
{
    const Object* o = doc.find(piece);
    if (!o || !o->pattern) {
        if (why) *why = "Not a pattern piece.";
        return false;
    }
    PatternPiece p = *o->pattern;
    PatternPin pin;
    pin.name = nextPinName(doc);
    pin.target = target;
    p.pins.push_back(pin);
    if (name) *name = pin.name;
    return inStep(doc, "Pin", [&] { return putPiece(doc, piece, p); });
}

bool setPlacement(Document& doc, ObjectId piece, const ON_Xform& m, std::string* why)
{
    const Object* o = doc.find(piece);
    if (!o || !o->pattern || !curveOf(*o)) {
        if (why) *why = "Not a pattern piece.";
        return false;
    }
    return inStep(doc, "ArrangePieces", [&] {
        const Object* obj = doc.find(piece);
        if (const Object* proxy = proxyOf(doc, *obj)) {
            ON_Xform now = placementXform(doc, *obj), inv = now;
            inv.Invert();
            const ON_Xform d = m * inv;
            std::unique_ptr<ON_Geometry> g(proxy->geometry->Duplicate());
            g->Transform(d);
            if (!doc.replace(proxy->id, *g, &d)) return false;
            return putPiece(doc, piece, *doc.find(piece)->pattern);
        }
        const ObjectId proxy = makeProxy(doc, piece, m);
        if (!proxy) return false;
        PatternPiece p = *doc.find(piece)->pattern;
        p.proxy = doc.find(proxy)->uuid;
        return putPiece(doc, piece, p);
    });
}

bool arrangeAround(Document& doc, const std::vector<ObjectId>& pieces, ObjectId around, double gap, std::string* why, std::string* said)
{
    ON_BoundingBox box(ON_3dPoint::Origin, ON_3dPoint::Origin);
    if (around) {
        const Object* a = doc.find(around);
        if (!a || !a->geometry) {
            if (why) *why = "No object " + std::to_string(around) + " to arrange around.";
            return false;
        }
        box = objectBox(doc, *a);
        if (!box.IsValid()) {
            if (why) *why = "Object " + std::to_string(around) + " has no box.";
            return false;
        }
    }
    std::vector<ObjectId> list;
    for (ObjectId id : pieces)
        if (const Object* o = doc.find(id); o && o->pattern && curveOf(*o)) list.push_back(id);
    if (list.empty()) {
        if (why) *why = "No pattern pieces to arrange.";
        return false;
    }
    if (!(gap >= 0)) gap = 0;
    const ON_3dPoint c = box.Center();
    const ON_3dVector half = 0.5 * (box.m_max - box.m_min);
    const char* sideNames[4] = {"front", "back", "left", "right"};
    std::string words;
    return inStep(doc, "ArrangePieces", [&] {
        for (size_t i = 0; i < list.size(); ++i) {
            const Object* o = doc.find(list[i]);
            const int side = int(i % 4), ring = int(i / 4);
            const double out = gap * (1 + 2 * ring);
            ON_Plane target;
            switch (side) {
            case 0: target = ON_Plane(ON_3dPoint(c.x, c.y - half.y - out, c.z), ON_3dVector::XAxis, ON_3dVector::ZAxis); break;
            case 1: target = ON_Plane(ON_3dPoint(c.x, c.y + half.y + out, c.z), -ON_3dVector::XAxis, ON_3dVector::ZAxis); break;
            case 2: target = ON_Plane(ON_3dPoint(c.x - half.x - out, c.y, c.z), -ON_3dVector::YAxis, ON_3dVector::ZAxis); break;
            default: target = ON_Plane(ON_3dPoint(c.x + half.x + out, c.y, c.z), ON_3dVector::YAxis, ON_3dVector::ZAxis); break;
            }
            const ON_Plane from = piecePlane(*curveOf(*o), o->frame.IsValid() ? o->frame : ON_Plane::World_xy, doc.absoluteTolerance());
            ON_Xform m;
            m.Rotation(from, target);
            if (!setPlacement(doc, list[i], m, why)) return false;
            words += (words.empty() ? "" : ", ") + o->pattern->name + " " + sideNames[side] + (ring ? " (ring " + std::to_string(ring + 1) + ")" : "");
        }
        if (said) *said = words;
        return true;
    });
}

bool placePiece(Document& doc, ObjectId piece, const ON_3dPoint& at, ON_3dVector normal, ON_3dVector up, std::string* why, std::string* said)
{
    const Object* o = doc.find(piece);
    if (!o || !o->pattern || !curveOf(*o)) {
        if (why) *why = "Not a pattern piece.";
        return false;
    }
    if (!at.IsValid() || !normal.Unitize()) {
        if (why) *why = "place needs at=[x,y,z] and a normal that is not zero.";
        return false;
    }
    // Up made square to the normal; a fallback when it lies along it (or is not given).
    auto square = [&](ON_3dVector u) {
        u = u - (u * normal) * normal;
        return u.Unitize() ? u : ON_3dVector::ZeroVector;
    };
    ON_3dVector y = up.IsValid() ? square(up) : ON_3dVector::ZeroVector;
    if (y.IsZero()) y = square(ON_3dVector::YAxis);
    if (y.IsZero()) y = square(ON_3dVector::ZAxis);
    const ON_3dVector x = ON_CrossProduct(y, normal);
    const ON_Plane target(at, x, y);
    const ON_Plane from = piecePlane(*curveOf(*o), o->frame.IsValid() ? o->frame : ON_Plane::World_xy, doc.absoluteTolerance());
    const std::string name = o->pattern->name;
    ON_Xform m;
    m.Rotation(from, target);
    if (!setPlacement(doc, piece, m, why)) return false;
    if (said) {
        char b[256];
        std::snprintf(b, sizeof b, "%s placed at [%g, %g, %g], facing [%.3g, %.3g, %.3g], its up [%.3g, %.3g, %.3g], its x [%.3g, %.3g, %.3g]",
                      name.c_str(), at.x, at.y, at.z, normal.x, normal.y, normal.z, y.x, y.y, y.z, x.x, x.y, x.z);
        *said = b;
    }
    return true;
}

ClothParams clothParams(const Document& doc)
{
    ClothParams p;
    bool found = false;
    const std::string text = documentTextValue(doc, "DNURBS.Cloth", &found);
    if (!found || text.empty()) return p;
    JsonReader r{text, 0, {}};
    Json root;
    if (!r.value(root) || root.type != Json::Type::Object) return p;
    p.meshDensity = root.number("meshDensity", p.meshDensity);
    p.seamStrength = root.number("seamStrength", p.seamStrength);
    p.stiffness = root.number("stiffness", p.stiffness);
    p.damping = root.number("damping", p.damping);
    if (const Json* s = root.get("supports"); s && s->type == Json::Type::Array)
        for (const Json& j : s->a) {
            ClothSupport c;
            c.name = j.text("name");
            c.type = j.text("type", "sphere");
            if (const Json* v = j.get("visible"); v && v->type == Json::Type::Bool) c.visible = v->b;
            auto vec = [&](const char* k, ON_3dVector fallback) {
                const Json* v = j.get(k);
                if (!v || v->type != Json::Type::Array || v->a.size() < 3) return fallback;
                return ON_3dVector(v->a[0].n, v->a[1].n, v->a[2].n);
            };
            c.position = ON_3dPoint(vec("position", ON_3dVector::ZeroVector));
            c.size = vec("size", c.size);
            c.rotation = vec("rotation", c.rotation);
            c.source = j.text("source");
            p.supports.push_back(c);
        }
    return p;
}

void setClothParams(Document& doc, const ClothParams& p, const std::string& step)
{
    auto v3 = [](const ON_3dVector& v) { return "[" + num(v.x, 10) + ", " + num(v.y, 10) + ", " + num(v.z, 10) + "]"; };
    std::string t = "{\"meshDensity\": " + num(p.meshDensity, 10) + ", \"seamStrength\": " + num(p.seamStrength, 10) +
                    ", \"stiffness\": " + num(p.stiffness, 10) + ", \"damping\": " + num(p.damping, 10) + ", \"supports\": [";
    for (size_t i = 0; i < p.supports.size(); ++i) {
        const ClothSupport& s = p.supports[i];
        t += (i ? ", " : "") + std::string("{\"name\": ") + jsonString(s.name) + ", \"type\": " + jsonString(s.type) +
             ", \"visible\": " + (s.visible ? "true" : "false") + ", \"position\": " + v3(ON_3dVector(s.position)) + ", \"size\": " + v3(s.size) +
             ", \"rotation\": " + v3(s.rotation) + ", \"source\": " + jsonString(s.source) + "}";
    }
    t += "]}";
    doc.changeDocumentText("DNURBS.Cloth", t, step);
}

// ---- WEINKLE --------------------------------------------------------------------------------------------------------

bool looksLikeWeinkle(const std::string& text)
{
    const auto first = text.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
    if (first == std::string::npos || text[first] != '{') return false;
    return text.find("DONG_WEINKLE") != std::string::npos ||
           (text.find("\"panels\"") != std::string::npos && text.find("\"seams\"") != std::string::npos && text.find("\"arrangement\"") != std::string::npos);
}

bool importWeinkle(Document& doc, const std::string& text, WeinkleImport& out)
{
    JsonReader r{text, 0, {}};
    Json root;
    if (!r.value(root) || root.type != Json::Type::Object) {
        out.report = "Not a WEINKLE project: " + (r.error.empty() ? std::string("not a JSON object") : r.error) + ".";
        return false;
    }
    const Json* panels = root.get("panels");
    if (!panels || panels->type != Json::Type::Array) {
        out.report = "Not a WEINKLE project: there is no list of panels.";
        return false;
    }
    for (const auto& [k, v] : root.o)
        if (k != "app" && k != "version" && k != "exportedAt" && k != "sim" && k != "panels" && k != "seams" && k != "pins" && k != "supports")
            out.notMapped.push_back(k == "viewport" ? "viewport (the window's 3D/2D split: PatternView lays out its own)" : k);
    const double tol = doc.absoluteTolerance();
    const int layer = patternLayer(doc);
    std::map<std::string, ObjectId> byPanel;
    bool ok = inStep(doc, "Import WEINKLE", [&] {
        bool shapeMeta = false;
        for (const Json& pj : panels->a) {
            const Json* pts = pj.get("points");
            if (!pts || pts->type != Json::Type::Array || pts->a.size() < 3) continue;
            std::vector<ON_2dPoint> loc;
            for (const Json& q : pts->a) loc.emplace_back(q.number("x", 0), q.number("y", 0));
            if (pj.get("shapeMeta") && pj.get("shapeMeta")->type == Json::Type::Object) shapeMeta = true;
            // The 2D place: the tool's pattern plane (screen y down) on our xy plane (y up).
            const Json* pat = pj.get("pattern");
            const double px = pat ? pat->number("x", 0) : 0, py = pat ? pat->number("y", 0) : 0, rot = pat ? pat->number("rotation", 0) : 0;
            const ON_Plane frame2(ON_3dPoint(px, -py, 0), ON_3dVector(std::cos(rot), -std::sin(rot), 0), ON_3dVector(std::sin(rot), std::cos(rot), 0));
            ON_Polyline poly;
            for (const ON_2dPoint& l : loc) poly.Append(frame2.origin + l.x * frame2.xaxis + (-l.y) * frame2.yaxis);
            poly.Append(poly[0]);
            ON_PolylineCurve curve(poly);
            const ObjectId id = doc.add(curve, layer, &frame2);
            if (!id) continue;
            // The 3D place: the tool's arrangement (y up, Euler XYZ) in our z up.
            const Json* ar = pj.get("arrangement");
            const double ax = ar ? ar->number("x", 0) : 0, ay = ar ? ar->number("y", 120) : 120, az = ar ? ar->number("z", 0) : 0;
            const double rx = ar ? ar->number("rx", 0) : 0, ry = ar ? ar->number("ry", 0) : 0, rz = ar ? ar->number("rz", 0) : 0;
            ON_Xform Rx, Ry, Rz;
            Rx.Rotation(rx, ON_3dVector::XAxis, ON_3dPoint::Origin);
            Ry.Rotation(ry, ON_3dVector::YAxis, ON_3dPoint::Origin);
            Rz.Rotation(rz, ON_3dVector::ZAxis, ON_3dPoint::Origin);
            const ON_Xform R = Rx * Ry * Rz;
            const ON_3dVector ex = R * ON_3dVector::XAxis, ey = R * ON_3dVector::YAxis;
            const ON_Plane frame3(ON_3dPoint(zUp(ax, ay, az)), zUp(ex.x, ex.y, ex.z), zUp(ey.x, ey.y, ey.z));
            // Its edges: the tool's edge groups (or one a side), each a segment of ours, in its order.
            PatternPiece p;
            p.name = uniquePieceName(doc, pj.text("name", "Panel"), id);
            p.source = pj.text("id");
            p.rigid = pj.text("kind") == "rigid";
            p.color = colorFromHex(pj.text("color", "#f5f5f5"), ON_Color(245, 245, 245));
            p.shrink = std::clamp(pj.number("restScale", 1), 0.6, 1.4);
            p.force = std::clamp(pj.number("forceY", -120), -800.0, 800.0);
            p.autoCorners = false;
            std::vector<int> starts;
            if (const Json* eg = pj.get("edgeGroups"); eg && eg->type == Json::Type::Array && !eg->a.empty()) {
                for (const Json& g : eg->a) {
                    const Json* ind = g.get("indices");
                    starts.push_back(ind && ind->type == Json::Type::Array && !ind->a.empty() ? int(ind->a[0].n) : 0);
                }
            } else {
                for (size_t i = 0; i < loc.size(); ++i) starts.push_back(int(i));
            }
            const Object* obj = doc.find(id);
            PieceGeom g(*curveOf(*obj), obj->frame);
            for (int s : starts) p.cuts.push_back(g.norm(poly[std::clamp(s, 0, int(loc.size()) - 1)]));
            int nextId = 1;
            std::vector<PatternSegment> segs = followSegments(*curveOf(*obj), obj->frame, p, nextId);
            // Number them as the tool does: edge k is seg(k+1).
            std::vector<PatternSegment> numbered;
            for (size_t k = 0; k < starts.size(); ++k) {
                const ON_3dPoint at = poly[std::clamp(starts[k], 0, int(loc.size()) - 1)];
                const PatternSegment* best = nullptr;
                double bestD = 1e300;
                for (const PatternSegment& s : segs) {
                    const double d = g.at(s.start).DistanceTo(at);
                    if (d < bestD) bestD = d, best = &s;
                }
                if (!best) continue;
                PatternSegment s = *best;
                s.id = int(k) + 1;
                s.name = "seg" + std::to_string(s.id);
                numbered.push_back(s);
            }
            std::sort(numbered.begin(), numbered.end(), [](const PatternSegment& a, const PatternSegment& b) { return a.start < b.start; });
            p.segments = numbered;
            p.nextSegment = int(starts.size()) + 1;
            doc.setObjectName(id, p.name);
            putPiece(doc, id, p);
            ON_Xform m;
            m.Rotation(frame2, frame3);
            const ObjectId proxy = makeProxy(doc, id, m);
            if (proxy) {
                p.proxy = doc.find(proxy)->uuid;
                putPiece(doc, id, p);
                out.ids.push_back(id);
                out.ids.push_back(proxy);
            } else {
                out.ids.push_back(id);
            }
            if (!p.source.empty()) byPanel[p.source] = id;
            ++out.pieces;
        }
        if (shapeMeta) out.notMapped.push_back("shapeMeta (the ellipse's sizes: its points carry the shape)");
        // Seams: kept on their A side's piece.
        int seamNo = 0;
        if (const Json* seams = root.get("seams"); seams && seams->type == Json::Type::Array)
            for (const Json& sj : seams->a) {
                const Json* a = sj.get("a");
                const Json* b = sj.get("b");
                if (!a || !b) continue;
                auto pa = byPanel.find(a->text("panelId")), pb = byPanel.find(b->text("panelId"));
                if (pa == byPanel.end() || pb == byPanel.end()) continue;
                PatternSeam s;
                s.name = "seam" + std::to_string(++seamNo);
                s.source = sj.text("id");
                s.a = {doc.find(pa->second)->uuid, int(a->number("edgeIdx", 0)) + 1};
                s.b = {{doc.find(pb->second)->uuid, int(b->number("edgeIdx", 0)) + 1}};
                if (a->get("startAt") || b->get("startAt")) s.reversed = a->number("startAt", 0) != b->number("startAt", 0);
                else if (const Json* rv = sj.get("reversed"); rv && rv->type == Json::Type::Bool) s.reversed = rv->b;
                PatternPiece p = *doc.find(pa->second)->pattern;
                p.seams.push_back(s);
                putPiece(doc, pa->second, p);
                ++out.seams;
            }
        int pinNo = 0;
        if (const Json* pins = root.get("pins"); pins && pins->type == Json::Type::Array)
            for (const Json& pj : pins->a) {
                auto pp = byPanel.find(pj.text("panelId"));
                if (pp == byPanel.end()) continue;
                PatternPin pin;
                pin.name = "pin" + std::to_string(++pinNo);
                pin.source = pj.text("id");
                pin.particle = int(pj.number("particleIndex", -1));
                if (const Json* t = pj.get("target")) pin.target = ON_3dPoint(zUp(t->number("x", 0), t->number("y", 0), t->number("z", 0)));
                PatternPiece p = *doc.find(pp->second)->pattern;
                p.pins.push_back(pin);
                putPiece(doc, pp->second, p);
                ++out.pins;
            }
        ClothParams params = clothParams(doc);
        if (const Json* sim = root.get("sim"); sim && sim->type == Json::Type::Object) {
            params.meshDensity = sim->number("meshDensity", params.meshDensity);
            params.seamStrength = sim->number("seamStrength", params.seamStrength);
            params.stiffness = sim->number("stiffness", params.stiffness);
            params.damping = sim->number("damping", params.damping);
        }
        int supportNo = int(params.supports.size());
        if (const Json* sup = root.get("supports"); sup && sup->type == Json::Type::Array)
            for (const Json& sj : sup->a) {
                ClothSupport s;
                s.name = "support" + std::to_string(++supportNo);
                s.source = sj.text("id");
                s.type = sj.text("type", "sphere");
                if (const Json* v = sj.get("visible"); v && v->type == Json::Type::Bool) s.visible = v->b;
                if (const Json* p = sj.get("position")) s.position = ON_3dPoint(zUp(p->number("x", 0), p->number("y", 100), p->number("z", 0)));
                if (const Json* sc = sj.get("scale")) s.size = ON_3dVector(sc->number("x", 120), sc->number("z", 120), sc->number("y", 120));
                if (const Json* ro = sj.get("rotation")) s.rotation = ON_3dVector(ro->number("x", 0), ro->number("y", 0), ro->number("z", 0));
                params.supports.push_back(s);
                ++out.supports;
            }
        setClothParams(doc, params, "Import WEINKLE");
        return out.pieces > 0;
    });
    (void)tol;
    if (!ok) {
        out.report = "The WEINKLE project has no panels that could be read.";
        return false;
    }
    out.report = "WEINKLE project: " + std::to_string(out.pieces) + " pieces (on the 版片 layer, placed in 3D on 版片摆放), " +
                 std::to_string(out.seams) + " seams, " + std::to_string(out.pins) + " pins, " + std::to_string(out.supports) +
                 " supports and the solver's parameters (kept for ClothSim, card 63B).";
    if (!out.notMapped.empty()) {
        out.report += " Not taken:";
        for (const std::string& n : out.notMapped) out.report += " " + n + ";";
    }
    return true;
}

// ---- words ------------------------------------------------------------------------------------------------------------

Info pieceInfo(const Document& doc, const Object& o)
{
    const PatternPiece& p = *o.pattern;
    Info r = Info::mapOf();
    r.set("name", Info::of(p.name));
    r.set("id", Info::of(double(o.id)));
    if (const Object* proxy = proxyOf(doc, o)) r.set("placement_id", Info::of(double(proxy->id)));
    r.set("kind", Info::of(p.rigid ? "rigid" : "cloth"));
    r.set("shrink", Info::of(p.shrink));
    r.set("force", Info::of(p.force));
    r.set("color", Info::of(hexColor(p.color)));
    r.set("thickness", Info::of(p.thickness));
    r.set("grain", Info::of(grainDegrees(o)));
    if (!p.fabric.empty()) r.set("fabric", Info::of(p.fabric));
    if (!p.grain) r.set("grain_auto", Info::of(true));
    std::string w;
    if (!isPatternCurve(*o.geometry, doc.absoluteTolerance(), &w)) r.set("problem", Info::of("the curve is " + w));
    std::vector<Info> segs;
    for (const PatternSegment& s : p.segments) {
        Info si = Info::mapOf();
        si.set("name", Info::of(p.name + "." + s.name));
        si.set("id", Info::of(s.id));
        si.set("length", Info::of(segmentLength(o, s)));
        segs.push_back(si);
    }
    r.set("segments", Info::listOf(std::move(segs)));
    const ON_Xform m = placementXform(doc, o);
    const ON_Curve* c = curveOf(o);
    if (c) {
        ON_3dPoint centre = piecePlane(*c, o.frame, doc.absoluteTolerance()).origin;
        ON_3dVector normal = o.frame.zaxis;
        centre.Transform(m);
        normal.Transform(m);
        Info pl = Info::mapOf();
        pl.set("center", Info::of(centre));
        pl.set("normal", Info::of(normal));
        r.set("placement", pl);
    }
    if (!p.pins.empty()) {
        std::vector<Info> pins;
        for (const PatternPin& pin : p.pins) {
            Info pi = Info::mapOf();
            pi.set("name", Info::of(pin.name));
            pi.set("target", Info::of(pin.target));
            if (pin.particle >= 0) pi.set("weinkle_particle", Info::of(pin.particle));
            pins.push_back(pi);
        }
        r.set("pins", Info::listOf(std::move(pins)));
    }
    if (!p.gone.empty()) {
        std::vector<Info> g;
        for (const std::string& s : p.gone) g.push_back(Info::of(s));
        r.set("lost_segments", Info::listOf(std::move(g)));
    }
    return r;
}

Info seamInfo(const Document& doc, const SeamAt& at)
{
    const PatternSeam& s = *at.seam;
    Info r = Info::mapOf();
    r.set("name", Info::of(s.name));
    r.set("a", Info::of(segmentRefName(doc, s.a)));
    std::vector<Info> b;
    for (const SeamSide& x : s.b) b.push_back(Info::of(segmentRefName(doc, x)));
    r.set("b", Info::listOf(std::move(b)));
    r.set("reversed", Info::of(s.reversed));
    r.set("strength", Info::of(s.strength));
    r.set("kind", Info::of(s.kind));
    const SeamCheck c = checkSeam(doc, s);
    r.set("length_a", Info::of(c.lengthA));
    r.set("length_b", Info::of(c.lengthB));
    r.set("difference", Info::of(c.difference));
    if (c.mismatch) r.set("mismatch", Info::of(true));
    if (c.broken) r.set("broken", Info::of(true));
    r.set("words", Info::of(c.words));
    // Card 63D: as the pieces are placed in 3D, do the seam's ends meet their near ends, or cross (a twist)?
    if (!c.broken) {
        const std::vector<SeamPair> e = seamPairs(doc, s, 2, true);
        if (e.size() == 2) {
            const double given = e[0].a.DistanceTo(e[0].b) + e[1].a.DistanceTo(e[1].b);
            const double swapped = e[0].a.DistanceTo(e[1].b) + e[1].a.DistanceTo(e[0].b);
            const bool crossed = swapped < 0.7 * given && given - swapped > doc.absoluteTolerance();
            r.set("placed_ends", Info::of(std::string(crossed ? "cross" : "meet")));
        }
    }
    return r;
}

Info patternInfo(const Document& doc)
{
    Info r = Info::mapOf();
    std::vector<Info> pieces, seams;
    for (const Object* o : pieceObjects(doc)) pieces.push_back(pieceInfo(doc, *o));
    for (const SeamAt& s : allSeams(doc)) seams.push_back(seamInfo(doc, s));
    r.set("pieces", Info::listOf(std::move(pieces)));
    r.set("seams", Info::listOf(std::move(seams)));
    const ClothParams p = clothParams(doc);
    Info params = Info::mapOf();
    params.set("meshDensity", Info::of(p.meshDensity));
    params.set("seamStrength", Info::of(p.seamStrength));
    params.set("stiffness", Info::of(p.stiffness));
    params.set("damping", Info::of(p.damping));
    r.set("params", params);
    std::vector<Info> sup;
    for (const ClothSupport& s : p.supports) {
        Info si = Info::mapOf();
        si.set("name", Info::of(s.name));
        si.set("type", Info::of(s.type));
        si.set("position", Info::of(s.position));
        si.set("size", Info::of(s.size));
        if (!s.visible) si.set("visible", Info::of(false));
        sup.push_back(si);
    }
    r.set("supports", Info::listOf(std::move(sup)));
    return r;
}

std::string patternWords(const Document& doc)
{
    std::string out;
    for (const Object* o : pieceObjects(doc)) {
        const PatternPiece& p = *o->pattern;
        out += p.name + " (object " + std::to_string(o->id) + ", " + (p.rigid ? "rigid" : "cloth") + "):";
        for (const PatternSegment& s : p.segments) out += " " + s.name + " " + num(segmentLength(*o, s));
        out += "\n";
    }
    for (const SeamAt& s : allSeams(doc)) {
        out += s.seam->name + ": " + segmentRefName(doc, s.seam->a) + " to ";
        for (size_t i = 0; i < s.seam->b.size(); ++i) out += (i ? " + " : "") + segmentRefName(doc, s.seam->b[i]);
        const SeamCheck c = checkSeam(doc, *s.seam);
        out += (s.seam->reversed ? " (reversed)" : "") + std::string("; ") + c.words + (c.mismatch ? " [mismatch]" : "") + "\n";
    }
    return out.empty() ? "No pattern pieces." : out;
}

// ---- the overlay ------------------------------------------------------------------------------------------------------

ON_Color segmentColor(int i)
{
    static const ON_Color c[] = {ON_Color(90, 140, 220), ON_Color(80, 175, 120), ON_Color(200, 120, 70), ON_Color(150, 100, 200),
                                 ON_Color(60, 170, 180), ON_Color(190, 90, 140), ON_Color(120, 150, 60), ON_Color(110, 110, 170)};
    return c[size_t(std::max(0, i)) % (sizeof c / sizeof c[0])];
}

ON_Color seamColor(int i)
{
    static const ON_Color c[] = {ON_Color(230, 40, 120), ON_Color(20, 150, 230), ON_Color(40, 190, 90), ON_Color(240, 110, 20),
                                 ON_Color(150, 60, 220), ON_Color(0, 175, 165), ON_Color(200, 30, 30), ON_Color(120, 90, 50)};
    return c[size_t(std::max(0, i)) % (sizeof c / sizeof c[0])];
}

PatternOverlay patternOverlay(const Document& doc, int side)
{
    PatternOverlay ov;
    const auto pieces = pieceObjects(doc);
    if (pieces.empty()) return ov;
    std::vector<bool> places;
    if (side != 2) places.push_back(false);
    if (side != 1) places.push_back(true);
    // Sewn segments in their seam's colour.
    std::map<std::pair<std::string, int>, ON_Color> sewn;
    const auto seams = allSeams(doc);
    std::vector<SeamCheck> checks;
    for (size_t k = 0; k < seams.size(); ++k) {
        checks.push_back(checkSeam(doc, *seams[k].seam));
        const ON_Color col = checks.back().mismatch ? kMismatchColor : seamColor(int(k));
        sewn[{uuidText(seams[k].seam->a.piece), seams[k].seam->a.segment}] = col;
        for (const SeamSide& b : seams[k].seam->b) sewn[{uuidText(b.piece), b.segment}] = col;
    }
    for (bool placed : places)
        for (const Object* o : pieces) {
            if (!placed && !doc.isVisible(*o)) continue;
            if (placed) {
                const Object* proxy = proxyOf(doc, *o);
                if (proxy && !doc.isVisible(*proxy)) continue;
                if (!proxy && !o->pattern->placement.IsValid()) continue;
            }
            const PatternPiece& p = *o->pattern;
            for (size_t i = 0; i < p.segments.size(); ++i) {
                const PatternSegment& s = p.segments[i];
                const auto it = sewn.find({uuidText(o->uuid), s.id});
                PatternOverlay::Line l;
                l.points = segmentPoints(doc, *o, s, std::clamp(int(s.length * 160), 8, 96), placed);
                l.color = it != sewn.end() ? it->second : segmentColor(int(i));
                l.width = it != sewn.end() ? 4.f : 2.f;
                ov.lines.push_back(std::move(l));
                if (!placed) ov.labels.push_back({segmentPointAt(doc, *o, s, 0.5, false), s.name, segmentColor(int(i))});
            }
            const ON_Curve* c = curveOf(*o);
            if (!c) continue;
            ON_Plane pl = piecePlane(*c, o->frame, doc.absoluteTolerance());
            ON_3dPoint centre = pl.origin;
            if (placed) centre.Transform(placementXform(doc, *o));
            ov.labels.push_back({centre, p.name + (p.rigid ? " (rigid)" : ""), ON_Color(40, 40, 40)});
            if (!placed) {  // the grain line through the middle
                PieceGeom g(*c, o->frame);
                const double a = grainDegrees(*o) * ON_PI / 180;
                const ON_3dVector d = std::cos(a) * o->frame.xaxis + std::sin(a) * o->frame.yaxis;
                const double half = 0.3 * std::max(g.bsize.x, g.bsize.y);
                PatternOverlay::Line l;
                l.points = {centre - half * d, centre + half * d};
                l.color = ON_Color(120, 120, 120);
                l.width = 1.f;
                l.dashed = true;
                ov.lines.push_back(l);
                ov.arrows.push_back({centre + half * d, d, ON_Color(120, 120, 120)});
            }
        }
    // Seams: a dashed line from A's middle to each B's, the name (and the difference) at its middle, and where each side
    // starts (the ends that meet carry the same arrow direction).
    for (size_t k = 0; k < seams.size(); ++k) {
        const PatternSeam& s = *seams[k].seam;
        const ON_Color col = checks[k].mismatch ? kMismatchColor : seamColor(int(k));
        for (bool placed : places) {
            const auto pairs = seamPairs(doc, s, 41, placed);
            if (pairs.size() < 2) continue;
            const ON_3dPoint am = pairs[20].a;
            std::set<int> drawn;
            for (const SeamPair& sp : pairs) {
                if (!drawn.insert(sp.bIndex).second) continue;
                // The middle of this B: the pair nearest its middle.
                const Object* pb = pieceByUuid(doc, s.b[size_t(sp.bIndex)].piece);
                const PatternSegment* sb = pb ? segmentOf(*pb->pattern, s.b[size_t(sp.bIndex)].segment) : nullptr;
                if (!sb) continue;
                PatternOverlay::Line l;
                l.points = {am, segmentPointAt(doc, *pb, *sb, 0.5, placed)};
                l.color = col;
                l.width = 1.2f;
                l.dashed = true;
                ov.lines.push_back(l);
                if (drawn.size() == 1) {
                    std::string text = s.name;
                    if (checks[k].mismatch) text += " " + tr("differs by %1", num(checks[k].difference, 3));
                    ov.labels.push_back({0.5 * (l.points[0] + l.points[1]), text, col});
                }
            }
            // Direction marks near the start: A's at s = 0.15, B's at the matching point, both pointing the way s grows.
            const SeamPair& p0 = pairs[6];
            const SeamPair& p1 = pairs[7];
            ov.arrows.push_back({p0.a, p1.a - p0.a, col});
            ov.arrows.push_back({p0.b, p1.b - p0.b, col});
        }
    }
    return ov;
}

std::optional<Document::LayerOverride> patternLayerOverride(const Document& doc, int side)
{
    const int pl = findPatternLayer(doc);
    if (pl < 0 || side == 0) return std::nullopt;
    Document::LayerOverride o;
    if (side == 1) {
        for (int i = 0; i < int(doc.layers().size()); ++i)
            if (i != pl) o.hide.insert(i);
        o.show.insert(pl);
    } else {
        o.hide.insert(pl);
    }
    return o;
}

PatternDrawScope::PatternDrawScope(const Document& d, int side) : doc(d)
{
    if (side == 0) return;
    if (auto o = patternLayerOverride(d, side)) {
        d.setDrawingLayerOverride(std::move(o));
        on = true;
    }
}

PatternDrawScope::~PatternDrawScope()
{
    if (on) doc.setDrawingLayerOverride(std::nullopt);
}

// ---- 3dm --------------------------------------------------------------------------------------------------------------

void patternToAttributes(const Object& o, ON_3dmObjectAttributes& attrs)
{
    if (!o.pattern) return;
    auto* d = new PatternData;
    d->piece = *o.pattern;
    d->piece.followed.reset();
    if (!attrs.AttachUserData(d)) delete d;
}

void patternFromAttributes(Document& doc, ObjectId id, const ON_3dmObjectAttributes& attrs)
{
    const auto* d = PatternData::Cast(attrs.GetUserData(PatternData::m_PatternData_class_rtti.Uuid()));
    const Object* o = doc.find(id);
    if (!d || !o) return;
    auto p = std::make_shared<PatternPiece>(d->piece);
    p->followed = o->geometry;
    doc.setObjectPattern(id, p);
}

}  // namespace dn
