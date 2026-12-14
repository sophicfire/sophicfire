// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48A: arches and the Ionic volute as construction step graphs (core/TraceryArches.h, docs/commands/arches_mouldings.md).
#include "core/TraceryArches.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

namespace dn::tracery {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string num(double v)
{
    if (std::fabs(v) < 5e-13) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.10g", v);
    return buf;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return c == '-' || c == '_' || c == ' '; }), s.end());
    return s;
}

// One intrados arc: on circle `on` from `from` to `to`, `way` (short or via:X).
struct Piece {
    std::string name, on, from, to, way;
    bool concave = false;  // its centre lies outside the arch (an ogee's upper arcs): the extrados is offset inwards
};

}  // namespace

const std::vector<std::string>& archTypes()
{
    static const std::vector<std::string> t = {"semicircular", "equilateral", "lancet",  "drop", "segmental",
                                               "three-centred", "five-centred", "ogee", "tudor"};
    return t;
}

std::string canonicalArchType(const std::string& name)
{
    static const std::map<std::string, std::string> alias = {
        {"semicircular", "semicircular"}, {"semicircle", "semicircular"}, {"round", "semicircular"}, {"roman", "semicircular"},
        {"equilateral", "equilateral"},   {"pointed", "equilateral"},     {"gothic", "equilateral"},  {"lancet", "lancet"},
        {"drop", "drop"},                 {"depressed", "drop"},          {"segmental", "segmental"}, {"segment", "segmental"},
        {"threecentred", "three-centred"}, {"threecentered", "three-centred"}, {"basket", "three-centred"},
        {"baskethandle", "three-centred"}, {"3", "three-centred"},        {"fivecentred", "five-centred"},
        {"fivecentered", "five-centred"}, {"5", "five-centred"},          {"ogee", "ogee"},           {"keel", "ogee"},
        {"tudor", "tudor"},               {"fourcentred", "tudor"},       {"fourcentered", "tudor"},  {"4", "tudor"},
    };
    auto it = alias.find(lower(name));
    return it == alias.end() ? std::string() : it->second;
}

namespace {

struct Resolved {
    std::string type;
    double rise = 0, ratio = 0, lower = 0;
};

std::optional<Resolved> resolveSpec(const ArchSpec& s, std::string* why)
{
    auto no = [&](const std::string& w) -> std::optional<Resolved> {
        if (why) *why = w;
        return std::nullopt;
    };
    Resolved r;
    r.type = canonicalArchType(s.type);
    if (r.type.empty()) return no("no arch type '" + s.type + "' (semicircular, equilateral, lancet, drop, segmental, three-centred, five-centred, ogee, tudor)");
    const double S = s.span;
    if (!(S > 0)) return no("the span must be more than 0");
    if (s.rise < 0 || s.ratio < 0 || s.lower < 0 || s.depth < 0) return no("rise, ratio, lower and depth are lengths or ratios above 0");
    const double a = S / 2;
    const bool given = s.rise > 0;
    const double eps = 1e-9 * S;
    if (r.type == "semicircular") {
        if (given && std::fabs(s.rise - a) > eps) return no("a semicircular arch rises half its span (" + num(a) + "); a lower one is segmental, a flatter one three-centred");
        r.rise = a;
    } else if (r.type == "equilateral") {
        if (given && std::fabs(s.rise - S * std::sqrt(3.0) / 2) > eps)
            return no("an equilateral arch rises span x sqrt(3)/2 (" + num(S * std::sqrt(3.0) / 2) + "); a higher one is a lancet, a lower one a drop arch");
        r.rise = S * std::sqrt(3.0) / 2;
        r.ratio = 1;
    } else if (r.type == "lancet" || r.type == "drop") {
        // the radius from the rise: h^2 = r s - s^2/4
        if (given && s.ratio > 0) return no("give the rise or the ratio of a " + r.type + " arch, not both");
        double k = s.ratio > 0 ? s.ratio : given ? (s.rise * s.rise + S * S / 4) / (S * S) : (r.type == "lancet" ? 1.5 : 0.75);
        if (r.type == "lancet" && !(k > 1 + 1e-9))
            return no("a lancet's centres lie outside the span: radius over the span (" + num(k) + ") must be more than 1, the rise more than " +
                      num(S * std::sqrt(3.0) / 2));
        if (r.type == "drop" && !(k > 0.5 + 1e-9 && k < 1 - 1e-9))
            return no("a drop arch's centres lie inside the span: radius over the span (" + num(k) + ") between 1/2 and 1, the rise between " +
                      num(a) + " and " + num(S * std::sqrt(3.0) / 2));
        r.ratio = k;
        r.rise = std::sqrt(k * S * S - S * S / 4);
    } else if (r.type == "segmental") {
        r.rise = given ? s.rise : S / 4;
        if (!(r.rise < a - eps)) return no("a segmental arch rises less than half its span (" + num(a) + "); at half it is semicircular");
    } else if (r.type == "three-centred" || r.type == "five-centred") {
        r.rise = given ? s.rise : (r.type == "three-centred" ? S / 3 : S * 0.3);
        if (!(r.rise < a - eps)) return no("a " + r.type + " arch is flatter than a half circle: its rise must be less than half the span (" + num(a) + ")");
    } else if (r.type == "ogee") {
        r.rise = given ? s.rise : S * 0.75;
        r.lower = s.lower > 0 ? s.lower : 0.3;
        const double r1 = r.lower * S;
        if (!(r1 < (a * a + r.rise * r.rise) / (2 * a) - eps))
            return no("the ogee's lower arcs (radius " + num(r1) + ") are too big for its rise: the upper arcs would have no radius");
        if (r1 > a + eps) return no("the ogee's lower arcs' centres must lie in their half of the span (lower at most 1/2)");
        const double r2 = (a * a + r.rise * r.rise) / (2 * a) - r1;
        if (s.depth >= r2 - eps)
            return no("the ring (" + num(s.depth) + " deep) is deeper than the ogee's upper arcs' radius (" + num(r2) + "): their extrados would turn inside out");
    } else if (r.type == "tudor") {
        r.rise = given ? s.rise : S * 0.3;
        r.lower = s.lower > 0 ? s.lower : 1.0 / 6;
        r.ratio = s.ratio > 0 ? s.ratio : 2.2;
        if (!(r.rise < a - eps)) return no("a Tudor arch is flatter than a half circle: its rise must be less than half the span (" + num(a) + ")");
        if (!(r.lower * S < r.rise)) return no("the Tudor arch's springing arcs (radius " + num(r.lower * S) + ") must be smaller than its rise");
        if (!(r.ratio > 1)) return no("the Tudor arch's Ratio (its upper radius over the radius that would make it round-topped) must be more than 1 for a point");
    }
    return r;
}

}  // namespace

std::optional<double> archRise(const ArchSpec& s, std::string* why)
{
    auto r = resolveSpec(s, why);
    if (!r) return std::nullopt;
    return r->rise;
}

ArchJoints archJoints(const std::string& type)
{
    const std::string t = canonicalArchType(type);
    if (t == "semicircular" || t == "segmental") return {{"arch"}, {}};
    if (t == "equilateral" || t == "lancet" || t == "drop") return {{"west", "east"}, {false}};
    if (t == "three-centred") return {{"west", "crown", "east"}, {true, true}};
    if (t == "five-centred") return {{"west", "haunch_w", "crown", "haunch_e", "east"}, {true, true, true, true}};
    if (t == "ogee" || t == "tudor") return {{"west", "upper_w", "upper_e", "east"}, {true, false, true}};
    return {};
}

std::optional<std::string> archText(const ArchSpec& s, std::string* why)
{
    auto rs = resolveSpec(s, why);
    if (!rs) return std::nullopt;
    const Resolved& r = *rs;
    std::ostringstream o;
    o << "# " << r.type << " arch (card 48A): span s, built on its springings A and B\n";
    o << "s = number " << num(s.span) << "  # the span\n";
    o << "A = point " << num(s.at.x) << " " << num(s.at.y) << "  # the left springing\n";
    o << "B = polar A s " << num(s.angle) << "  # the right springing (drag it: the span)\n";
    o << "M = mid A B  # the middle of the span\n";
    o << "Base = line A B  # the springing line\n";
    o << "Ax = mediator A B  # the axis, upwards\n";
    std::vector<Piece> pieces;
    std::vector<std::string> apexJoints;  // joints where two arcs meet in a point (not tangent)
    bool capped = false;                  // the ogee: its upper arcs are tangent to the axis, so their offsets never meet
    const std::string& t = r.type;
    if (t == "semicircular") {
        o << "K = circle M A  # struck from the middle of the span\n";
        o << "Top = meet K Ax left:Base  # the crown\n";
        pieces = {{"arch", "K", "A", "B", "via:Top"}};
    } else if (t == "equilateral" || t == "lancet" || t == "drop") {
        if (t == "equilateral") {
            o << "KW = circle B A  # the west arc, struck from the far springing: radius = span\n";
            o << "KE = circle A B  # the east arc, struck from A\n";
        } else {
            o << "k = number " << num(r.ratio) << "  # the radius over the span (" << (t == "lancet" ? "more than 1: centres outside the span" : "1/2 to 1: centres inside the span") << ")\n";
            o << "CW = divide A B k  # the west arc's centre, on the springing line\n";
            o << "CE = divide B A k  # the east arc's centre\n";
            o << "KW = circle CW A\n";
            o << "KE = circle CE B\n";
        }
        o << "Top = meet KW KE left:Base  # the point of the arch\n";
        pieces = {{"west", "KW", "A", "Top", "short"}, {"east", "KE", "Top", "B", "short"}};
        apexJoints = {"Top"};
    } else if (t == "segmental") {
        o << "h = number " << num(r.rise) << "  # the rise (less than half the span)\n";
        o << "Top = apex A B h  # the crown, h above the middle of the span\n";
        o << "K = circle3 A Top B  # one arc through the springings and the crown\n";
        pieces = {{"arch", "K", "A", "B", "via:Top"}};
    } else if (t == "three-centred") {
        o << "h = number " << num(r.rise) << "  # the rise (less than half the span)\n";
        o << "Top = apex A B h  # the crown\n";
        o << "Ka = circle M A  # the half span swung up onto the axis\n";
        o << "P = meet Ka Ax left:Base\n";
        o << "Kd = circle Top P  # radius: half span less the rise\n";
        o << "Chord = line A Top\n";
        o << "E = meet Kd Chord near:A  # that difference marked down the chord from the crown\n";
        o << "Me = mediator A E  # its mediator holds both centres\n";
        o << "C1 = meet Me Base  # the springing arcs' centre\n";
        o << "C2 = meet Me Ax  # the crown arc's centre, below the springing line\n";
        o << "K1 = circle C1 A\n";
        o << "K2 = circle C2 Top\n";
        o << "L21 = line C2 C1\n";
        o << "J = meet K1 L21 far:C2  # the joint: on the line of both centres, so the arcs are tangent\n";
        o << "JR = mirror J Ax\n";
        o << "K1R = mirror K1 Ax\n";
        pieces = {{"west", "K1", "A", "J", "short"}, {"crown", "K2", "J", "JR", "via:Top"}, {"east", "K1R", "JR", "B", "short"}};
    } else if (t == "five-centred") {
        o << "h = number " << num(r.rise) << "  # the rise (less than half the span)\n";
        o << "Top = apex A B h  # the crown\n";
        o << "C1 = divide A B 2*h^2/s^2  # the springing arc's centre: radius h^2/a (a = s/2), the curve's own at the springing\n";
        o << "K1 = circle C1 A\n";
        o << "K3a = circle Top s^2/(4*h)  # the crown radius a^2/h\n";
        o << "C3 = meet K3a Ax near:M  # the crown arc's centre, on the axis below\n";
        o << "K3 = circle C3 Top\n";
        o << "L13 = line C1 C3\n";
        o << "K2 = tangent K1 K3 sqrt(s*h/2) around:K1 in:K3 left:L13  # the haunch arc (radius sqrt(a h)) touching both\n";
        o << "J1 = touch K1 K2\n";
        o << "J2 = touch K2 K3\n";
        o << "J1R = mirror J1 Ax\n";
        o << "J2R = mirror J2 Ax\n";
        o << "K1R = mirror K1 Ax\n";
        o << "K2R = mirror K2 Ax\n";
        pieces = {{"west", "K1", "A", "J1", "short"},
                  {"haunch_w", "K2", "J1", "J2", "short"},
                  {"crown", "K3", "J2", "J2R", "via:Top"},
                  {"haunch_e", "K2R", "J2R", "J1R", "short"},
                  {"east", "K1R", "J1R", "B", "short"}};
    } else if (t == "ogee") {
        o << "h = number " << num(r.rise) << "  # the rise\n";
        o << "q = number " << num(r.lower) << "  # the lower arcs' radius over the span\n";
        o << "Top = apex A B h  # the point\n";
        o << "C1 = divide A B q  # the lower (convex) arc's centre, on the springing line\n";
        o << "K1 = circle C1 A\n";
        o << "H = parallel Base Top  # the level of the point: the upper centres lie on it\n";
        o << "K2a = circle Top (dist(A,M)^2+h^2)/(2*dist(A,M))-radius(K1)  # the upper radius that makes the reverse curve meet\n";
        o << "C2 = meet K2a H left:Ax  # the upper (concave) arc's centre, outside the arch\n";
        o << "K2 = circle C2 Top\n";
        o << "J = touch K1 K2  # the reverse curve's turning point (tangent)\n";
        o << "JR = mirror J Ax\n";
        o << "K1R = mirror K1 Ax\n";
        o << "K2R = mirror K2 Ax\n";
        pieces = {{"west", "K1", "A", "J", "short"}, {"upper_w", "K2", "J", "Top", "short", true}, {"upper_e", "K2R", "Top", "JR", "short", true},
                  {"east", "K1R", "JR", "B", "short"}};
        apexJoints = {"Top"};
        capped = true;
    } else if (t == "tudor") {
        o << "h = number " << num(r.rise) << "  # the rise (less than half the span)\n";
        o << "q = number " << num(r.lower) << "  # the springing arcs' radius over the span\n";
        o << "u = number " << num(r.ratio) << "  # the upper arcs' radius over the one that would close the arch round-topped (above 1: pointed)\n";
        o << "Top = apex A B h  # the point\n";
        o << "C1 = divide A B q  # the springing arc's centre, on the springing line\n";
        o << "K1 = circle C1 A\n";
        o << "rr = expr ((dist(A,M)-radius(K1))^2+h^2-radius(K1)^2)/(2*(h-radius(K1)))  # the radius centred on the axis: a round top\n";
        o << "K2 = tangent K1 Top u*rr around:K1 right:Ax  # the long upper arc through the point, round the springing arc\n";
        o << "J = touch K1 K2  # where they meet tangent\n";
        o << "JR = mirror J Ax\n";
        o << "K1R = mirror K1 Ax\n";
        o << "K2R = mirror K2 Ax\n";
        pieces = {{"west", "K1", "A", "J", "short"}, {"upper_w", "K2", "J", "Top", "short"}, {"upper_e", "K2R", "Top", "JR", "short"},
                  {"east", "K1R", "JR", "B", "short"}};
        apexJoints = {"Top"};
    }
    for (const Piece& p : pieces) o << p.name << ": arc " << p.on << " from " << p.from << " to " << p.to << " " << p.way << "\n";
    if (s.depth > 0) {
        // The ring: every circle offset by the depth; the extrados points where the offset circles meet the springing
        // line, touch (where the arcs are tangent the offsets are too), or meet (at a point).
        o << "d = number " << num(s.depth) << "  # the ring's depth (the voussoirs)\n";
        std::set<std::string> done;
        for (const Piece& p : pieces)
            if (done.insert(p.on).second) o << p.on << "o = offset " << p.on << (p.concave ? " -d  # concave: inwards\n" : " d\n");
        o << "Ao = meet " << pieces.front().on << "o Base near:A  # the extrados' springings\n";
        o << "Bo = meet " << pieces.back().on << "o Base near:B\n";
        for (size_t i = 0; i + 1 < pieces.size(); ++i) {
            const std::string& j = pieces[i].to;
            const bool apex = std::find(apexJoints.begin(), apexJoints.end(), j) != apexJoints.end();
            if (apex && capped) {
                o << j << "Wo = meet " << pieces[i].on << "o H near:" << j << "  # the extrados stops at the level of the point (a finial sits there)\n";
                o << j << "Eo = mirror " << j << "Wo Ax\n";
            } else if (apex)
                o << j << "o = meet " << pieces[i].on << "o " << pieces[i + 1].on << "o left:Base\n";
            else
                o << j << "o = touch " << pieces[i].on << "o " << pieces[i + 1].on << "o\n";
        }
        for (const Piece& p : pieces)
            if (p.way.rfind("via:", 0) == 0) o << p.way.substr(4) << "o = meet " << p.on << "o Ax left:Base\n";
        std::string loop = "ring: loop";
        for (const Piece& p : pieces) loop += " " + p.name;
        o << "jamb_e: segment B Bo\n";
        loop += " jamb_e";
        auto endName = [&](const std::string& pt, bool asStart) {
            if (capped && std::find(apexJoints.begin(), apexJoints.end(), pt) != apexJoints.end()) return pt + (asStart ? "Eo" : "Wo");
            return pt + "o";
        };
        for (size_t i = pieces.size(); i-- > 0;) {
            const Piece& p = pieces[i];
            const std::string way = p.way.rfind("via:", 0) == 0 ? p.way + "o" : p.way;
            o << p.name << "_x: arc " << p.on << "o from " << endName(p.from, true) << " to " << endName(p.to, false) << " " << way << "\n";
            loop += " " + p.name + "_x";
            if (capped && i > 0 && std::find(apexJoints.begin(), apexJoints.end(), p.from) != apexJoints.end()) {
                o << "cap: segment " << p.from << "Wo " << p.from << "Eo\n";
                loop += " cap";
            }
        }
        o << "jamb_w: segment Ao A\n";
        loop += " jamb_w";
        o << loop << "\n";
    }
    return o.str();
}

std::optional<Graph> archGraph(const ArchSpec& s, const std::string& name, std::string* why)
{
    auto text = archText(s, why);
    if (!text) return std::nullopt;
    return fromText(*text, name, why);
}

// ---------------------------------------------------------------- the volute

std::optional<std::string> voluteText(const VoluteSpec& s, std::string* why)
{
    auto no = [&](const std::string& w) -> std::optional<std::string> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (s.turns < 1 || s.turns > 6) return no("a volute of 1 to 6 turns");
    if (!(s.ratio >= 0.2 && s.ratio <= 0.95)) return no("the ratio per turn between 0.2 and 0.95");
    if (!(s.eye > 0)) return no("the eye's radius must be more than 0");
    if (!(s.radius > s.eye * 1.5)) return no("the first radius must be well over the eye's (1.5 times at least)");
    const int n = 4 * s.turns;
    const double sign = s.left ? -1 : 1;
    std::ostringstream o;
    o << "# Ionic volute (card 48A): " << s.turns << " turns of quarter circles chained tangent, the centres stepping round a square spiral into the eye\n";
    o << "R = number " << num(s.radius) << "  # the first quarter's radius: the top of the volute above its centre\n";
    o << "ey = number " << num(s.eye) << "  # the eye's radius\n";
    o << "k = number " << num(s.ratio) << "  # each turn's steps this much of the turn before\n";
    o << "O = point " << num(s.at.x) << " " << num(s.at.y) << "  # the eye's centre\n";
    o << "q = expr k^(1/4)  # the steps shrink by q each quarter\n";
    o << "d = expr (R-ey)*(1-q)/(1-q^" << n << ")  # the first step: all " << n << " steps add up to R less the eye\n";
    o << "Eye = circle O ey\n";
    // Built from the eye outwards: the centre after the last arc is the eye's (O); each centre lies one step back
    // against the direction of the joint it leads to.
    auto jointAngle = [&](int i) {  // the direction from centre i to the end of arc i (i = 0: to the right of the top)
        double a = -90.0 * i;
        a = std::fmod(a, 360.0);
        if (a < 0) a += 360;
        if (s.left) a = std::fmod(540.0 - a, 360.0);  // mirrored: 180 - a
        return a;
    };
    for (int i = n - 1; i >= 0; --i) {
        const std::string from = i == n - 1 ? "O" : "P" + std::to_string(i + 1);
        o << "P" << i << " = polar " << from << " d*q^" << i << " " << num(std::fmod(jointAngle(i) + 180.0, 360.0)) << "  # centre " << i
          << (i == n - 1 ? " (one step from the eye's centre)" : "") << "\n";
    }
    o << "S0 = polar P0 R " << num(90) << "  # the top of the volute\n";
    o << "K0 = circle P0 S0\n";
    for (int i = 0; i < n; ++i) {
        o << "S" << i + 1 << " = polar P" << i << " radius(K" << i << ") " << num(jointAngle(i)) << "  # the end of quarter " << i << "\n";
        if (i + 1 < n) o << "K" << i + 1 << " = circle P" << i + 1 << " S" << i + 1 << "  # the next centre lies on the same line: tangent\n";
    }
    for (int i = 0; i < n; ++i) o << "v" << i << ": arc K" << i << " from S" << i << " to S" << i + 1 << " " << (sign > 0 ? "cw" : "ccw") << "\n";
    o << "eye: circle Eye\n";
    return o.str();
}

std::optional<Graph> voluteGraph(const VoluteSpec& s, const std::string& name, std::string* why)
{
    auto text = voluteText(s, why);
    if (!text) return std::nullopt;
    return fromText(*text, name, why);
}

// ---------------------------------------------------------------- construction drawings

namespace {

Vec2 at(Vec2 c, double r, double a) { return {c.x + r * std::cos(a), c.y + r * std::sin(a)}; }

std::string esc(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '&') o += "&amp;";
        else o += c;
    }
    return o;
}

void flatten(const ProductCurve& c, std::vector<ProductCurve>& out)
{
    if (c.parts.empty()) out.push_back(c);
    for (const ProductCurve& q : c.parts) flatten(q, out);
}

}  // namespace

std::string sheetSvg(const std::vector<SheetPanel>& panels, double ppu, const std::string& heading)
{
    // the extent: product curves (and their circles' centres when not too far), points, shifted
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    auto grow = [&](Vec2 p) {
        x0 = std::min(x0, p.x);
        y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x);
        y1 = std::max(y1, p.y);
    };
    for (const SheetPanel& sp : panels) {
        if (!sp.eval) continue;
        for (const ProductResult& pr : sp.eval->products)
            for (const ProductCurve& c0 : pr.curves) {
                std::vector<ProductCurve> cs;
                flatten(c0, cs);
                for (const ProductCurve& c : cs) {
                    if (c.isArc)
                        for (int k = 0; k <= 16; ++k) {
                            const Vec2 p = at(c.c, c.r, c.a0 + c.sweep * k / 16);
                            grow({p.x + sp.shift.x, p.y + sp.shift.y});
                        }
                    else {
                        grow({c.p0.x + sp.shift.x, c.p0.y + sp.shift.y});
                        grow({c.p1.x + sp.shift.x, c.p1.y + sp.shift.y});
                    }
                }
            }
    }
    if (x0 > x1) x0 = y0 = 0, x1 = y1 = 1;
    // the centres near enough to draw (an arc's radius at most 1.2 times its panel's width) widen the sheet too
    for (const SheetPanel& sp : panels) {
        if (!sp.eval) continue;
        std::vector<ProductCurve> cs;
        for (const ProductResult& pr : sp.eval->products)
            for (const ProductCurve& c0 : pr.curves) flatten(c0, cs);
        double a = 1e300, b = -1e300;
        for (const ProductCurve& c : cs)
            for (int k = 0; k <= 8; ++k) {
                const Vec2 p = c.isArc ? at(c.c, c.r, c.a0 + c.sweep * k / 8) : (k < 4 ? c.p0 : c.p1);
                a = std::min(a, p.x);
                b = std::max(b, p.x);
            }
        for (const ProductCurve& c : cs)
            if (c.isArc && !c.full && c.r <= 1.2 * (b - a)) grow({c.c.x + sp.shift.x, c.c.y + sp.shift.y});
    }
    const double h = y1 - y0;
    const double margin = 0.06 * h + 24 / ppu;
    const double vx0 = x0 - margin, vx1 = x1 + margin, vy0 = y0 - margin - 60 / ppu, vy1 = y1 + margin + (heading.empty() ? 0 : 34 / ppu);
    const int W = int(std::ceil((vx1 - vx0) * ppu)), H = int(std::ceil((vy1 - vy0) * ppu));
    auto X = [&](double x) { return (x - vx0) * ppu; };
    auto Y = [&](double y) { return (vy1 - y) * ppu; };
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(2);
    o << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << W << "\" height=\"" << H << "\" viewBox=\"0 0 " << W << " " << H << "\">\n";
    o << "<rect width=\"100%\" height=\"100%\" fill=\"#f7f4ec\"/>\n";
    o << "<defs><clipPath id=\"sheet\"><rect x=\"0\" y=\"0\" width=\"" << W << "\" height=\"" << H << "\"/></clipPath></defs>\n<g clip-path=\"url(#sheet)\">\n";
    if (!heading.empty())
        o << "<text x=\"" << W / 2.0 << "\" y=\"26\" text-anchor=\"middle\" font-family=\"Georgia, serif\" font-size=\"19\" fill=\"#2a2722\">" << esc(heading) << "</text>\n";
    const char* ink = "#1f1c18";
    const char* faint = "#9b9384";
    const char* red = "#b0412e";
    for (const SheetPanel& sp : panels) {
        if (!sp.graph || !sp.eval) continue;
        const Graph& g = *sp.graph;
        const Evaluation& e = *sp.eval;
        const Vec2 sh = sp.shift;
        auto P = [&](Vec2 p) { return Vec2{X(p.x + sh.x), Y(p.y + sh.y)}; };
        double px0 = 1e300, px1 = -1e300, py0 = 1e300;
        std::vector<ProductCurve> curves;
        for (const ProductResult& pr : e.products)
            for (const ProductCurve& c : pr.curves) flatten(c, curves);
        for (const ProductCurve& c : curves) {
            auto g2 = [&](Vec2 p) {
                px0 = std::min(px0, p.x);
                px1 = std::max(px1, p.x);
                py0 = std::min(py0, p.y);
            };
            if (c.isArc)
                for (int k = 0; k <= 8; ++k) g2(at(c.c, c.r, c.a0 + c.sweep * k / 8));
            else {
                g2(c.p0);
                g2(c.p1);
            }
        }
        const double size = std::max(1e-9, px1 - px0);
        // the springing line and the axis, where the graph has them
        for (const auto& [name, r] : e.items) {
            if (r.value.kind != Value::Kind::Line) continue;
            if (name != "Base" && name != "Ax") continue;
            const Vec2 d = r.value.dir, c = r.value.p;  // Base runs through A, Ax through the middle of the span
            const double back = name == "Base" ? 0.15 * size : 0.2 * size, on = name == "Base" ? 1.15 * size : 0.95 * size;
            const Vec2 a{c.x - d.x * back, c.y - d.y * back}, b{c.x + d.x * on, c.y + d.y * on};
            const Vec2 A = P(a), B = P(b);
            o << "<line x1=\"" << A.x << "\" y1=\"" << A.y << "\" x2=\"" << B.x << "\" y2=\"" << B.y << "\" stroke=\"" << faint
              << "\" stroke-width=\"0.6\" stroke-dasharray=\"" << (name == "Ax" ? "9 3 2 3" : "6 3") << "\"/>\n";
        }
        // each arc's circle carried on a little beyond its ends, its centre, and radius lines to its ends
        std::set<std::string> centresDrawn;
        for (const ProductCurve& c : curves) {
            if (!c.isArc || c.full) continue;
            const double ext = std::min(0.35, 0.25 * std::fabs(c.sweep) + 0.12);
            const double sg = c.sweep > 0 ? 1 : -1;
            for (int side = 0; side < 2; ++side) {
                const double t0 = side == 0 ? c.a0 - sg * ext : c.a0 + c.sweep;
                const double t1 = side == 0 ? c.a0 : c.a0 + c.sweep + sg * ext;
                const Vec2 a = P(at(c.c, c.r, t0)), b = P(at(c.c, c.r, t1));
                o << "<path d=\"M " << a.x << " " << a.y << " A " << c.r * ppu << " " << c.r * ppu << " 0 0 " << ((t1 - t0) > 0 ? 0 : 1) << " " << b.x << " "
                  << b.y << "\" fill=\"none\" stroke=\"" << faint << "\" stroke-width=\"0.6\" stroke-dasharray=\"3 2.5\"/>\n";
            }
            if (c.key.find("_x") != std::string::npos || c.key.find("/o") != std::string::npos) continue;  // the extrados: its centre is the intrados'
            if (c.r > 1.2 * size) {  // a flat arc: its centre is far off the sheet; a short stub points to it
                for (double t : {c.a0, c.a0 + c.sweep}) {
                    const Vec2 e = at(c.c, c.r, t), in = at(c.c, c.r - 0.16 * size, t);
                    const Vec2 E = P(e), I = P(in);
                    o << "<line x1=\"" << E.x << "\" y1=\"" << E.y << "\" x2=\"" << I.x << "\" y2=\"" << I.y << "\" stroke=\"" << faint
                      << "\" stroke-width=\"0.5\" stroke-dasharray=\"2 2\"/>\n";
                }
                continue;
            }
            const Vec2 C = P(c.c);
            for (double t : {c.a0, c.a0 + c.sweep}) {
                const Vec2 E = P(at(c.c, c.r, t));
                o << "<line x1=\"" << C.x << "\" y1=\"" << C.y << "\" x2=\"" << E.x << "\" y2=\"" << E.y << "\" stroke=\"" << faint << "\" stroke-width=\"0.5\"/>\n";
            }
            char key[64];
            std::snprintf(key, sizeof key, "%.4f,%.4f", c.c.x, c.c.y);
            if (!centresDrawn.insert(key).second) continue;
            o << "<path d=\"M " << C.x - 5 << " " << C.y << " h 10 M " << C.x << " " << C.y - 5 << " v 10\" stroke=\"" << red << "\" stroke-width=\"1\"/>\n";
        }
        // the products in ink
        for (const ProductCurve& c : curves) {
            const bool outer = c.key.find("_x") != std::string::npos || c.key.find("jamb") != std::string::npos;
            const double sw = outer ? 1.3 : 2.1;
            if (c.isArc && c.full) {
                const Vec2 C = P(c.c);
                o << "<circle cx=\"" << C.x << "\" cy=\"" << C.y << "\" r=\"" << c.r * ppu << "\" fill=\"none\" stroke=\"" << ink << "\" stroke-width=\"" << sw << "\"/>\n";
            } else if (c.isArc) {
                const Vec2 a = P(at(c.c, c.r, c.a0)), b = P(at(c.c, c.r, c.a0 + c.sweep));
                o << "<path d=\"M " << a.x << " " << a.y << " A " << c.r * ppu << " " << c.r * ppu << " 0 " << (std::fabs(c.sweep) > kPi ? 1 : 0) << " "
                  << (c.sweep > 0 ? 0 : 1) << " " << b.x << " " << b.y << "\" fill=\"none\" stroke=\"" << ink << "\" stroke-width=\"" << sw
                  << "\" stroke-linecap=\"round\"/>\n";
            } else {
                const Vec2 a = P(c.p0), b = P(c.p1);
                o << "<line x1=\"" << a.x << "\" y1=\"" << a.y << "\" x2=\"" << b.x << "\" y2=\"" << b.y << "\" stroke=\"" << ink << "\" stroke-width=\"" << sw
                  << "\" stroke-linecap=\"round\"/>\n";
            }
        }
        // named points: springings, crown, joints, centres (when on the sheet)
        for (size_t i = 0; i < g.items.size() && i < e.items.size(); ++i) {
            const Item& it = g.items[i];
            const ItemResult& r = e.items[i].second;
            if (r.value.kind != Value::Kind::Point) continue;
            const std::string& n = it.name;
            const bool joint = n == "A" || n == "B" || n == "Top" || n == "J" || n == "J1" || n == "J2" || n == "JR" || n == "J1R" || n == "J2R";
            const bool centre = n.size() >= 2 && n[0] == 'C' && std::isdigit(static_cast<unsigned char>(n[1])) && n.size() <= 3;
            const bool centreW = n == "CW" || n == "CE";
            if (!joint && !centre && !centreW) continue;
            const Vec2 v = r.value.p;
            if (v.y + sh.y < y0 - 1e-9 || v.y + sh.y > y1 + 1e-9) continue;  // off the sheet
            const Vec2 p = P(v);
            if (joint) o << "<circle cx=\"" << p.x << "\" cy=\"" << p.y << "\" r=\"2.3\" fill=\"" << ink << "\"/>\n";
            o << "<text x=\"" << p.x + 5 << "\" y=\"" << p.y + (joint ? -5 : 13) << "\" font-family=\"Georgia, serif\" font-style=\"italic\" font-size=\"11\" fill=\""
              << (joint ? "#3b372f" : red) << "\">" << esc(n) << "</text>\n";
        }
        // the centres of the arcs named in the products (circle items centred on a point step are named above)
        const Vec2 tt{X((px0 + px1) / 2 + sh.x), Y(y0)};
        o << "<text x=\"" << tt.x << "\" y=\"" << tt.y + 36 << "\" text-anchor=\"middle\" font-family=\"Georgia, serif\" font-size=\"14\" fill=\"#2a2722\">"
          << esc(sp.title) << "</text>\n";
        if (!sp.caption.empty())
            o << "<text x=\"" << tt.x << "\" y=\"" << tt.y + 53 << "\" text-anchor=\"middle\" font-family=\"Georgia, serif\" font-size=\"10.5\" fill=\"#6b6558\">"
              << esc(sp.caption) << "</text>\n";
    }
    o << "</g>\n</svg>\n";
    return o.str();
}

}  // namespace dn::tracery
