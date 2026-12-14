// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/NodeValue.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace dn::nodes {

const char* typeName(Type t)
{
    switch (t) {
    case Type::Any: return "Any";
    case Type::Number: return "Number";
    case Type::Integer: return "Integer";
    case Type::Boolean: return "Boolean";
    case Type::Text: return "Text";
    case Type::Point: return "Point";
    case Type::Vector: return "Vector";
    case Type::Plane: return "Plane";
    case Type::Geometry: return "Geometry";
    case Type::Colour: return "Colour";
    }
    return "Any";
}

Type Value::type() const
{
    switch (v.index()) {
    case 1: return Type::Number;
    case 2: return Type::Integer;
    case 3: return Type::Boolean;
    case 4: return Type::Text;
    case 5: return Type::Point;
    case 6: return Type::Vector;
    case 7: return Type::Plane;
    case 8: return Type::Geometry;
    case 9: return Type::Colour;
    default: return Type::Any;
    }
}

namespace {

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double d)
{
    if (std::abs(d) < 1e-12) d = 0;  // no "-0"
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.12g", d);
    return buf;
}

// "x,y,z" or "x,y" (z 0).
std::optional<ON_3dPoint> readTriple(const std::string& text)
{
    std::vector<double> parts;
    std::string cur;
    for (char c : text + ",") {
        if (c == ',') {
            const auto d = readNumber(cur);
            if (!d) return std::nullopt;
            parts.push_back(*d);
            cur.clear();
        } else cur += c;
    }
    if (parts.size() == 2) return ON_3dPoint(parts[0], parts[1], 0);
    if (parts.size() == 3) return ON_3dPoint(parts[0], parts[1], parts[2]);
    return std::nullopt;
}

std::optional<double> scalar(const Value& v)
{
    if (const double* d = v.asNumber()) return *d;
    if (const long long* i = v.asInteger()) return double(*i);
    if (const bool* b = v.asBoolean()) return *b ? 1.0 : 0.0;
    if (const std::string* s = v.asText()) {
        const std::string l = lower(trim(*s));
        if (l == "yes" || l == "true" || l == "on") return 1.0;
        if (l == "no" || l == "false" || l == "off") return 0.0;
        return readNumber(*s);
    }
    return std::nullopt;
}

}  // namespace

Value readTyped(const std::string& text)
{
    const std::string t = trim(text);
    if (const auto d = readNumber(t)) {
        const bool whole = !t.empty() && t.find_first_not_of("+-0123456789") == std::string::npos;
        if (whole && std::fabs(*d) < 9e15) return Value::integer((long long)*d);
        return Value::number(*d);
    }
    return Value::text(text);
}

Value readInput(const std::string& text)
{
    if (const auto p = readTriple(trim(text))) return Value::point(*p);
    return readTyped(text);
}

std::optional<ON_Plane> readPlaneText(const std::string& text)
{
    // "O(x,y,z) X(x,y,z) Z(x,y,z)" as toText writes a plane; X may be left out ("O(..) Z(..)": an X axis is chosen).
    std::string t;
    for (char c : text)
        if (!std::isspace((unsigned char)c)) t += char(std::toupper((unsigned char)c));
    // Card 64E: the world planes by name, as the XY / XZ / YZ Plane nodes give them (a scoring agent typed "XZ" for a
    // facade and was refused).
    if (t == "XY" || t == "TOP" || t == "XYPLANE") return ON_Plane::World_xy;
    if (t == "XZ" || t == "FRONT" || t == "XZPLANE") return ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
    if (t == "YZ" || t == "RIGHT" || t == "YZPLANE") return ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
    auto part =[&](char letter) -> std::optional<ON_3dPoint> {
        const size_t at = t.find(std::string(1, letter) + "(");
        if (at == std::string::npos) return std::nullopt;
        const size_t end = t.find(')', at);
        if (end == std::string::npos) return std::nullopt;
        return readTriple(t.substr(at + 2, end - at - 2));
    };
    const auto o = part('O'), x = part('X'), z = part('Z');
    if (!o || !z || ON_3dVector(*z).IsTiny()) return std::nullopt;
    ON_Plane pl;
    if (x) {
        ON_3dVector zx = ON_3dVector(*z), xx = ON_3dVector(*x);
        const ON_3dVector y = ON_CrossProduct(zx, xx);
        if (y.IsTiny()) return std::nullopt;
        pl = ON_Plane(*o, xx, y);
    } else
        pl = ON_Plane(*o, ON_3dVector(*z));
    if (!pl.IsValid()) return std::nullopt;
    return pl;
}

std::vector<std::string> splitValues(const std::string& text)
{
    std::vector<std::string> out;
    std::string cur;
    int depth = 0;
    auto push = [&] {
        const std::string t = trim(cur);
        if (!t.empty()) out.push_back(t);
        cur.clear();
    };
    for (char c : text) {
        if (c == '{' || c == '[' || c == '(') ++depth;
        if ((c == '}' || c == ']' || c == ')') && depth > 0) --depth;
        if (c == ';' && depth == 0) push();
        else cur += c;
    }
    push();
    return out;
}

std::vector<std::string> splitTextValues(const std::string& text)
{
    const std::vector<std::string> parts = splitValues(text);
    if (parts.size() <= 1 && !text.empty() && text.find(';') == std::string::npos) return {text};
    return parts;
}

std::optional<double> readNumber(const std::string& text)
{
    const std::string t = trim(text);
    if (t.empty()) return std::nullopt;
    char* end = nullptr;
    const double d = std::strtod(t.c_str(), &end);
    if (end != t.c_str() + t.size() || !std::isfinite(d)) return std::nullopt;
    return d;
}

std::string colourText(const ON_Color& c)
{
    char buf[16];
    // openNURBS keeps transparency in its "alpha" (0 opaque); we write opacity, as people mean alpha (255 opaque).
    if (c.Alpha() > 0) std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.Red(), c.Green(), c.Blue(), 255 - c.Alpha());
    else std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return buf;
}

std::optional<ON_Color> readColour(const std::string& text)
{
    const std::string t = lower(trim(text));
    if (t.empty()) return std::nullopt;
    auto make = [](int r, int g, int b, int a) {
        ON_Color c(r, g, b);
        c.SetAlpha(255 - a);  // openNURBS: transparency
        return c;
    };
    if (t[0] == '#') {
        std::vector<int> d;
        for (size_t i = 1; i < t.size(); ++i) {
            const char ch = t[i];
            if (ch >= '0' && ch <= '9') d.push_back(ch - '0');
            else if (ch >= 'a' && ch <= 'f') d.push_back(ch - 'a' + 10);
            else return std::nullopt;
        }
        if (d.size() == 3) return make(d[0] * 17, d[1] * 17, d[2] * 17, 255);
        if (d.size() == 6 || d.size() == 8) {
            const int a = d.size() == 8 ? d[6] * 16 + d[7] : 255;
            return make(d[0] * 16 + d[1], d[2] * 16 + d[3], d[4] * 16 + d[5], a);
        }
        return std::nullopt;
    }
    if (t.find(',') != std::string::npos) {
        std::vector<double> parts;
        std::string cur;
        for (char ch : t + ",") {
            if (ch == ',') {
                const auto d = readNumber(cur);
                if (!d || *d < 0 || *d > 255) return std::nullopt;
                parts.push_back(*d);
                cur.clear();
            } else cur += ch;
        }
        if (parts.size() != 3 && parts.size() != 4) return std::nullopt;
        auto ch = [&](size_t i) { return int(std::lround(parts[i])); };
        return make(ch(0), ch(1), ch(2), parts.size() == 4 ? ch(3) : 255);
    }
    static const std::vector<std::pair<const char*, unsigned>> names = {
        {"red", 0xff0000}, {"green", 0x00a000}, {"blue", 0x0000ff}, {"black", 0x000000}, {"white", 0xffffff},
        {"grey", 0x808080}, {"gray", 0x808080}, {"yellow", 0xffff00}, {"cyan", 0x00ffff}, {"magenta", 0xff00ff},
        {"orange", 0xff8000}, {"purple", 0x800080}, {"pink", 0xffc0cb}, {"brown", 0x8b4513}};
    for (const auto& [n, v] : names)
        if (t == n) return make(int(v >> 16), int((v >> 8) & 255), int(v & 255), 255);
    return std::nullopt;
}

std::string geometryKind(const ON_Geometry& g)
{
    if (ON_Point::Cast(&g)) return "Point";
    if (ON_PointCloud::Cast(&g)) return "Point Cloud";
    if (ON_Curve::Cast(&g)) return "Curve";
    if (const auto* b = ON_Brep::Cast(&g)) return b->m_F.Count() == 1 ? "Surface" : "Polysurface";
    if (const auto* e = ON_Extrusion::Cast(&g)) return e->IsCapped() ? "Polysurface" : "Surface";
    if (ON_Surface::Cast(&g)) return "Surface";
    if (ON_Mesh::Cast(&g)) return "Mesh";
    if (ON_SubD::Cast(&g)) return "SubD";
    if (ON_Annotation::Cast(&g) || ON_TextDot::Cast(&g)) return "Annotation";
    return "Geometry";
}

std::optional<Value> convert(const Value& value, Type to)
{
    const Type from = value.type();
    if (to == Type::Any || from == to || value.empty()) return value;  // N-B: an empty item stays empty (its place kept)
    if (from == Type::Any) return std::nullopt;
    switch (to) {
    case Type::Number:
        if (const auto d = scalar(value)) return Value::number(*d);
        return std::nullopt;
    case Type::Integer:
        if (const auto* c = value.asColour()) return Value::integer((long long)((c->Red() << 16) | (c->Green() << 8) | c->Blue()));
        if (const auto d = scalar(value)) return Value::integer((long long)std::llround(*d));
        return std::nullopt;
    case Type::Boolean:
        if (const auto d = scalar(value)) return Value::boolean(std::abs(*d) > 1e-12);
        return std::nullopt;
    case Type::Text: return Value::text(toText(value));
    case Type::Point:
        if (const auto* d = value.asVector()) return Value::point(ON_3dPoint(*d));
        if (const auto* s = value.asText())
            if (const auto p = readTriple(*s)) return Value::point(*p);
        if (const auto* p = value.asPlane()) return Value::point(p->origin);
        if (const auto* g = value.asGeometry())
            if (const auto* pt = ON_Point::Cast(g->get())) return Value::point(pt->point);
        return std::nullopt;
    case Type::Vector:
        if (const auto* p = value.asPoint()) return Value::vector(ON_3dVector(*p));
        if (const auto* s = value.asText())
            if (const auto p = readTriple(*s)) return Value::vector(ON_3dVector(*p));
        if (const auto* p = value.asPlane()) return Value::vector(p->zaxis);
        return std::nullopt;
    case Type::Plane: {
        // A point (a point value, a point object, or typed "30,0,0") is the world XY plane there (card N-G1).
        auto at = [](const ON_3dPoint& p) {
            ON_Plane pl = ON_Plane::World_xy;
            pl.origin = p;
            pl.UpdateEquation();
            return Value::plane(pl);
        };
        if (const auto* p = value.asPoint()) return at(*p);
        if (const auto* g = value.asGeometry())
            if (const auto* pt = ON_Point::Cast(g->get())) return at(pt->point);
        if (const auto* s = value.asText()) {
            if (const auto p = readTriple(*s)) return at(*p);
            if (const auto pl = readPlaneText(*s)) return Value::plane(*pl);
        }
        return std::nullopt;
    }
    case Type::Geometry:
        if (const auto* p = value.asPoint()) return Value::geometry(std::make_shared<ON_Point>(*p));
        if (const auto* s = value.asText())  // N-B: "3,3,0" typed where points are wanted (Load, Ground ...)
            if (const auto p = readTriple(*s)) return Value::geometry(std::make_shared<ON_Point>(*p));
        return std::nullopt;
    case Type::Colour:
        // Text as readColour reads it; a whole number as 0xRRGGBB (opaque).
        if (const auto* s = value.asText())
            if (const auto c = readColour(*s)) return Value::colour(*c);
        if (const auto* i = value.asInteger())
            if (*i >= 0 && *i <= 0xFFFFFF) return Value::colour(ON_Color(int((*i >> 16) & 255), int((*i >> 8) & 255), int(*i & 255)));
        return std::nullopt;
    case Type::Any: return value;
    }
    return std::nullopt;
}

std::string toText(const Value& value)
{
    if (const double* d = value.asNumber()) return num(*d);
    if (const long long* i = value.asInteger()) return std::to_string(*i);
    if (const bool* b = value.asBoolean()) return *b ? "Yes" : "No";
    if (const std::string* s = value.asText()) return *s;
    if (const ON_3dPoint* p = value.asPoint()) return num(p->x) + "," + num(p->y) + "," + num(p->z);
    if (const ON_3dVector* d = value.asVector()) return num(d->x) + "," + num(d->y) + "," + num(d->z);
    // Card N-G1: with its X axis, so a turn about Z shows.
    if (const ON_Plane* p = value.asPlane())
        return "O(" + toText(Value::point(p->origin)) + ") X(" + toText(Value::vector(p->xaxis)) + ") Z(" + toText(Value::vector(p->zaxis)) + ")";
    if (const auto* g = value.asGeometry()) return *g ? geometryKind(**g) : std::string("Geometry");
    if (const auto* c = value.asColour()) return colourText(*c);
    return {};
}

}  // namespace dn::nodes
