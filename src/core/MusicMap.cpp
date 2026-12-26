// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64C: the arithmetic of the music-to-space mapping nodes (see MusicMap.h).
#include "core/MusicMap.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>

#include "core/Tr.h"
#include "core/nodes/Json.h"

namespace dn::music::map {

namespace {

constexpr double kEps = 1e-9;

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool readNumber(const std::string& s, double& out)
{
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end && *end == 0 && std::isfinite(out);
}

// The entries of a plain-text list: lines or ';', '#' starting a comment.
std::vector<std::vector<std::string>> entries(const std::string& text)
{
    std::vector<std::vector<std::string>> out;
    std::string line;
    auto flush = [&] {
        std::string l = line;
        line.clear();
        const size_t hash = l.find('#');
        if (hash != std::string::npos) l.erase(hash);
        for (char& c : l)
            if (c == ',' || c == '\t') c = ' ';
        std::istringstream in(l);
        std::vector<std::string> words;
        for (std::string w; in >> w;) words.push_back(w);
        if (!words.empty()) out.push_back(std::move(words));
    };
    for (char c : text) {
        if (c == '\n' || c == ';' || c == '\r') flush();
        else line += c;
    }
    flush();
    return out;
}

bool looksJson(const std::string& text)
{
    const std::string t = trim(text);
    return !t.empty() && (t[0] == '[' || t[0] == '{');
}

}  // namespace

double mapRange(double v, double lo, double hi, double outLo, double outHi)
{
    if (!(std::abs(hi - lo) > kEps)) return 0.5 * (outLo + outHi);
    const double t = std::clamp((v - lo) / (hi - lo), 0.0, 1.0);
    return outLo + t * (outHi - outLo);
}

// ---- layout -----------------------------------------------------------------------------------------------------------

bool layoutFromWord(const std::string& word, Layout& out)
{
    const std::string w = lower(trim(word));
    if (w == "line" || w == "0") return out = Layout::Line, true;
    if (w == "curve" || w == "1") return out = Layout::Curve, true;
    if (w == "spiral" || w == "2") return out = Layout::Spiral, true;
    if (w == "circle" || w == "3") return out = Layout::Circle, true;
    if (w == "grid" || w == "4") return out = Layout::Grid, true;
    return false;
}

double beatsPerTurn(const LayoutSpec& s)
{
    if (s.beatsPerTurn > kEps) return s.beatsPerTurn;
    if (s.layout == Layout::Circle && s.length > kEps) return s.length;
    return 16;
}

Place place(const LayoutSpec& s, const Ev& e)
{
    Place p;
    switch (s.layout) {
    case Layout::Line:
    case Layout::Curve:
        p.along = e.start * s.beatLength;
        p.span = e.duration * s.beatLength;
        p.x = p.along;
        break;
    case Layout::Grid: {
        double col = 0;
        if (s.beatsPerRow > kEps) {
            p.row = int(std::floor(e.start / s.beatsPerRow + 1e-9));
            col = e.start - p.row * s.beatsPerRow;
        } else {
            p.row = std::max(0, e.bar - 1);
            col = e.beat;
        }
        p.x = col * s.beatLength;
        p.y = -p.row * s.rowSpacing;
        p.along = p.x;
        p.span = e.duration * s.beatLength;
        break;
    }
    case Layout::Circle:
    case Layout::Spiral: {
        const double turn = beatsPerTurn(s);
        const double sign = s.clockwise ? -1.0 : 1.0;
        const double sweep = 2 * ON_PI * e.start / turn;  // radians gone round since beat 0
        const double a = s.startAngle * ON_PI / 180.0 + sign * sweep;
        const double grow = s.layout == Layout::Spiral ? s.growth / (2 * ON_PI) : 0.0;  // radius gained a radian
        p.radius = s.radius + grow * sweep;
        p.angle = a * 180.0 / ON_PI;
        p.x = p.radius * std::cos(a);
        p.y = p.radius * std::sin(a);
        // The way round: the tangent of r(θ) = r0 + gθ, turning with the sign.
        const double dx = grow * std::cos(a) - p.radius * std::sin(a) * sign;
        const double dy = grow * std::sin(a) + p.radius * std::cos(a) * sign;
        const double len = std::hypot(dx, dy);
        if (len > kEps) p.tx = dx / len, p.ty = dy / len;
        p.along = s.radius * sweep + 0.5 * grow * sweep * sweep;  // the arc length, the radial part left out
        const double dSweep = 2 * ON_PI * e.duration / turn;
        p.span = (p.radius + 0.5 * grow * dSweep) * dSweep;
        break;
    }
    }
    return p;
}

// ---- bays ---------------------------------------------------------------------------------------------------------------

bool bayGroupFromWord(const std::string& word, BayGroup& out)
{
    const std::string w = lower(trim(word));
    if (w == "pulse" || w == "0") return out = BayGroup::Pulse, true;
    if (w == "beat" || w == "1") return out = BayGroup::Beat, true;
    if (w == "bar" || w == "2") return out = BayGroup::Bar, true;
    return false;
}

int baysInBar(int numerator, int denominator, BayGroup g)
{
    numerator = std::max(1, numerator);
    if (g == BayGroup::Bar) return 1;
    if (g == BayGroup::Pulse && denominator >= 8 && numerator > 3 && numerator % 3 == 0) return numerator / 3;  // compound
    return numerator;
}

bool secondaryAccent(int indexInBar, int n)
{
    if (indexInBar <= 0) return false;
    if (n == 2) return indexInBar == 1;
    return n >= 4 && n % 2 == 0 && indexInBar == n / 2;
}

std::vector<Bay> bays(const std::vector<BarIn>& bars, const BaySpec& s)
{
    std::vector<Bay> out;
    double x = 0;
    for (size_t b = 0; b < bars.size(); ++b) {
        const BarIn& bar = bars[b];
        const int n = baysInBar(bar.numerator, bar.denominator, s.group);
        const double each = bar.length / n;
        for (int i = 0; i < n; ++i) {
            Bay y;
            y.bar = int(b) + 1;
            y.inBar = i;
            y.count = n;
            y.start = bar.start + i * each;
            y.length = each;
            y.downbeat = i == 0;
            y.secondary = secondaryAccent(i, n);
            double w = s.bayWidth > kEps ? s.bayWidth : each * s.beatLength;
            if (y.downbeat) w *= s.downbeat;
            else if (y.secondary) w *= s.secondary;
            y.x0 = x;
            y.x1 = x + w;
            x = y.x1;
            out.push_back(y);
        }
    }
    return out;
}

bool parseMeter(const std::string& text, std::vector<BarIn>& out, std::string& why)
{
    out.clear();
    double at = 0;
    for (const auto& words : entries(text))
        for (const std::string& w0 : words) {
            std::string w = w0;
            int times = 1;
            const size_t star = w.find_first_of("*x");
            if (star != std::string::npos) {
                double t = 0;
                if (!readNumber(w.substr(star + 1), t) || t < 1 || t > 10000 || t != std::floor(t))
                    return why = tr("Meter: \"%1\" does not read as a time signature and a number of bars (4/4*2).", w0), false;
                times = int(t);
                w.erase(star);
            }
            const size_t slash = w.find('/');
            double n = 0, d = 0;
            if (slash == std::string::npos || !readNumber(w.substr(0, slash), n) || !readNumber(w.substr(slash + 1), d) || n < 1 || n > 64 || d < 1 ||
                d > 64 || n != std::floor(n) || d != std::floor(d))
                return why = tr("Meter: \"%1\" does not read as a time signature and a number of bars (4/4*2).", w0), false;
            for (int i = 0; i < times; ++i) {
                BarIn b;
                b.start = at;
                b.numerator = int(n);
                b.denominator = int(d);
                b.length = n * 4.0 / d;
                at += b.length;
                out.push_back(b);
            }
        }
    if (out.empty()) return why = tr("Give the bars: Read Music's Bars, or Meter as time signatures (4/4*2, 3/4)."), false;
    return true;
}

// ---- solid and void ----------------------------------------------------------------------------------------------------

std::vector<Opening> openings(const std::vector<Ev>& ev, const std::vector<int>& rowOf, const VoidSpec& s)
{
    std::vector<size_t> voids;
    for (size_t i = 0; i < ev.size() && i < rowOf.size(); ++i)
        if (rowOf[i] >= 0 && ev[i].rest() == s.restsAreVoid && ev[i].duration > kEps) voids.push_back(i);
    std::stable_sort(voids.begin(), voids.end(), [&](size_t a, size_t b) {
        if (rowOf[a] != rowOf[b]) return rowOf[a] < rowOf[b];
        return ev[a].start < ev[b].start - kEps;
    });
    std::vector<Opening> out;
    for (size_t i : voids) {
        const double a = ev[i].start, b = ev[i].start + ev[i].duration;
        if (s.merge && !out.empty() && out.back().row == rowOf[i] && a <= out.back().start + out.back().length + 1e-7) {
            Opening& o = out.back();
            o.length = std::max(o.start + o.length, b) - o.start;
            o.events.push_back(i);
            continue;
        }
        Opening o;
        o.row = rowOf[i];
        o.start = a;
        o.length = b - a;
        o.events.push_back(i);
        out.push_back(o);
    }
    std::vector<Opening> kept;
    for (Opening& o : out) {
        o.x0 = o.start * s.beatLength + 0.5 * s.mullion;
        o.x1 = (o.start + o.length) * s.beatLength - 0.5 * s.mullion;
        if (o.x1 - o.x0 > kEps) kept.push_back(std::move(o));
    }
    return kept;
}

// ---- density -------------------------------------------------------------------------------------------------------------

std::vector<Window> densityWindows(const std::vector<Ev>& ev, const std::vector<BarIn>& barsIn, const DensitySpec& s)
{
    double end = 0;
    for (const Ev& e : ev) end = std::max(end, e.start + e.duration);
    std::vector<std::pair<double, double>> spans;  // start, length
    if (s.window > kEps) {
        for (double a = 0; a < end - kEps; a += s.window) spans.push_back({a, s.window});
    } else {
        std::vector<BarIn> bars = barsIn;
        if (bars.empty()) {
            std::map<int, double> starts;
            for (const Ev& e : ev) starts.emplace(e.bar, e.start - e.beat);
            for (auto it = starts.begin(); it != starts.end(); ++it) {
                auto next = std::next(it);
                BarIn b;
                b.start = it->second;
                b.length = (next == starts.end() ? end : next->second) - it->second;
                if (b.length > kEps) bars.push_back(b);
            }
        }
        for (const BarIn& b : bars) spans.push_back({b.start, b.length});
    }
    std::vector<Window> out;
    for (const auto& [a, len] : spans) {
        Window w;
        w.start = a;
        w.length = len;
        for (const Ev& e : ev)
            if (!e.rest() && e.start >= a - 1e-7 && e.start < a + len - 1e-7) ++w.notes;
        w.density = len > kEps ? w.notes / len : 0;
        out.push_back(w);
    }
    double lo = 1e300, hi = -1e300;
    for (const Window& w : out) lo = std::min(lo, w.density), hi = std::max(hi, w.density);
    for (Window& w : out) {
        const double close = s.minSpacing, open = s.maxSpacing;
        const double want = s.denseIsClose ? mapRange(w.density, lo, hi, open, close) : mapRange(w.density, lo, hi, close, open);
        const double width = w.length * s.beatLength;
        int n = std::max(1, int(std::lround(width / std::max(want, kEps))));
        // Card 64E: the whole count of members keeps the spacing inside [Min Spacing, Max Spacing] where the bar allows
        // it (rounding alone gave 1000 for a 900 maximum in a 4000 bar; a scoring agent saw it).
        const double lo_ = std::min(close, open), hi_ = std::max(close, open);
        if (hi_ > kEps) n = std::max(n, int(std::ceil(width / hi_ - 1e-9)));
        if (lo_ > kEps) n = std::min(n, std::max(1, int(std::floor(width / lo_ + 1e-9))));
        w.spacing = width / n;
        const double x0 = w.start * s.beatLength;
        for (int k = 0; k < n; ++k) w.members.push_back(x0 + (k + 0.5) * w.spacing);
    }
    return out;
}

// ---- motifs ---------------------------------------------------------------------------------------------------------------

namespace {

bool keyValue(const std::string& w, std::string& key, std::string& value)
{
    const size_t eq = w.find('=');
    if (eq == std::string::npos || eq == 0) return false;
    key = lower(w.substr(0, eq));
    value = w.substr(eq + 1);
    return true;
}

}  // namespace

std::string relationFromAnalysis(const std::string& relation)
{
    const std::string low = lower(trim(relation));
    if (low.find_first_of(", ") == std::string::npos) return low;  // one word ("inversion+augmentation" too): as written
    std::vector<std::string> parts;
    std::string part;
    auto flush = [&] {
        std::istringstream in(part);
        std::string kept;
        for (std::string w; in >> w;) {
            double d = 0;
            if (w == "at" || w == "of" || w == "the" || w == "variant" || w == "theme") continue;
            if (readNumber(w, d)) continue;  // "+7": the occurrence's transpose says it
            if (w.size() > 1 && w[0] == 'x' && (std::isdigit(static_cast<unsigned char>(w[1])) || w[1] == '.')) continue;  // "x2", "x1/2": its factor
            kept += (kept.empty() ? "" : "-") + w;
        }
        if (!kept.empty()) parts.push_back(kept);
        part.clear();
    };
    for (char c : low) {
        if (c == ',') flush();
        else part += c;
    }
    flush();
    std::string out;
    for (const std::string& p : parts) out += (out.empty() ? "" : "+") + p;
    return out.empty() ? std::string("identity") : out;
}

bool relationOps(const std::string& relation, MotifOps& out, std::string& why)
{
    out = {};
    std::string r = relationFromAnalysis(relation);
    for (char& c : r)
        if (c == '_' || c == ' ') c = '-';
    std::vector<std::string> parts;
    std::string cur;
    for (char c : r + "+") {
        if (c == '+' || c == '|') {
            if (!cur.empty()) parts.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (parts.empty()) parts.push_back("identity");
    for (const std::string& p : parts) {
        if (p == "identity" || p == "original" || p == "prime" || p == "repeat" || p == "repetition" || p == "p" || p == "i0" || p == "theme" ||
            p == "variant")
            continue;
        if (p == "inversion" || p == "inverted" || p == "inv" || p == "i") out.mirrorY = true;
        else if (p == "retrograde" || p == "retro" || p == "r") out.mirrorX = true;
        else if (p == "retrograde-inversion" || p == "ri" || p == "inverted-retrograde")
            out.mirrorX = out.mirrorY = true;
        else if (p == "augmentation" || p == "augmented" || p == "aug")
            out.scaled = true, out.smaller = false;
        else if (p == "diminution" || p == "diminished" || p == "dim")
            out.scaled = true, out.smaller = true;
        else if (p == "transposition" || p == "transposed" || p == "t" || p == "sequence")
            out.moveY = true;
        else
            return why = tr("\"%1\" is not a motif relation (identity, inversion, retrograde, retrograde-inversion, augmentation, diminution, transposition).", p),
                   false;
    }
    return true;
}

bool parseOccurrences(const std::string& text, std::vector<Occurrence>& out, std::string& why)
{
    out.clear();
    if (looksJson(text)) {
        const auto j = json::parse(text, &why);
        if (!j) return why = tr("Occurrences: the JSON does not read (%1).", why), false;
        std::vector<const json::Value*> items;
        if (j->isArray())
            for (const json::Value& v : j->items) items.push_back(&v);
        else
            items.push_back(&*j);
        for (const json::Value* v : items) {
            if (!v->isObject() || !v->get("start")) return why = tr("Occurrences: each JSON item is an object with start, length and relation."), false;
            Occurrence o;
            o.start = v->num("start");
            o.length = v->num("length", v->num("duration"));
            o.relation = v->str("relation", v->str("transform", "identity"));
            o.factor = v->num("factor");
            o.transpose = v->num("transpose", v->num("interval"));
            o.motif = v->str("motif");
            out.push_back(o);
        }
    } else {
        for (const auto& words : entries(text)) {
            Occurrence o;
            std::vector<std::string> plain;
            for (const std::string& w : words) {
                std::string k, v;
                double d = 0;
                if (keyValue(w, k, v)) {
                    if (k == "start" && readNumber(v, d)) o.start = d;
                    else if ((k == "length" || k == "duration") && readNumber(v, d)) o.length = d;
                    else if (k == "relation" || k == "transform") o.relation = v;
                    else if (k == "factor" && readNumber(v, d)) o.factor = d;
                    else if ((k == "transpose" || k == "interval") && readNumber(v, d)) o.transpose = d;
                    else if (k == "motif") o.motif = v;
                    else return why = tr("Occurrences: \"%1\" is not start, length, relation, factor, transpose or motif.", w), false;
                } else {
                    plain.push_back(w);
                }
            }
            // start length relation factor transpose, in that order
            for (size_t i = 0; i < plain.size(); ++i) {
                double d = 0;
                const bool num = readNumber(plain[i], d);
                if (i == 0 || i == 1) {
                    if (!num) return why = tr("Occurrences: write each as start length relation [factor] [transpose] (\"%1\").", plain[i]), false;
                    (i == 0 ? o.start : o.length) = d;
                } else if (i == 2) {
                    o.relation = plain[i];
                } else if (i == 3 || i == 4) {
                    if (!num) return why = tr("Occurrences: write each as start length relation [factor] [transpose] (\"%1\").", plain[i]), false;
                    (i == 3 ? o.factor : o.transpose) = d;
                } else {
                    return why = tr("Occurrences: write each as start length relation [factor] [transpose] (\"%1\").", plain[i]), false;
                }
            }
            out.push_back(o);
        }
    }
    for (const Occurrence& o : out) {
        MotifOps ops;
        if (!relationOps(o.relation, ops, why)) return false;
        if (o.length < 0 || o.factor < 0) return why = tr("Occurrences: lengths and factors are not below 0."), false;
    }
    return true;
}

ON_Xform motifTransform(const Occurrence& o, const MotifOps& ops, const ON_Plane& plane, double x0, double x1, double y0, double y1,
                        const MotifSpec& s, double refLength, double& scale)
{
    scale = 1;
    if (ops.scaled) {
        double f = o.factor;
        if (!(f > kEps) && refLength > kEps && o.length > kEps) f = o.length / refLength;
        if (!(f > kEps)) f = s.factor > kEps ? (ops.smaller ? 1.0 / s.factor : s.factor) : 1.0;
        // a factor written as the size it grows by: diminution by 2 is a half
        if (ops.smaller && f > 1) f = 1.0 / f;
        if (!ops.smaller && f < 1 && o.factor > kEps) f = 1.0 / f;
        scale = f;
    }
    const double cx = 0.5 * (x0 + x1), cy = 0.5 * (y0 + y1);
    // In the plane's own coordinates: turn over about the middle, scale about the left middle, move into place.
    ON_Xform turn = ON_Xform::IdentityTransformation;
    turn.m_xform[0][0] = ops.mirrorX ? -1 : 1;
    turn.m_xform[0][3] = ops.mirrorX ? 2 * cx : 0;
    turn.m_xform[1][1] = ops.mirrorY ? -1 : 1;
    turn.m_xform[1][3] = ops.mirrorY ? 2 * cy : 0;
    ON_Xform grow = ON_Xform::IdentityTransformation;
    grow.m_xform[0][0] = grow.m_xform[1][1] = grow.m_xform[2][2] = scale;
    grow.m_xform[0][3] = x0 * (1 - scale);
    grow.m_xform[1][3] = cy * (1 - scale);
    grow.m_xform[2][3] = 0;
    ON_Xform move = ON_Xform::TranslationTransformation(o.start * s.beatLength - x0, ops.moveY || o.transpose != 0 ? o.transpose * s.pitchStep : 0, 0);
    ON_Xform toPlane, fromPlane;
    toPlane.ChangeBasis(ON_Plane::World_xy, plane);
    fromPlane.ChangeBasis(plane, ON_Plane::World_xy);
    return fromPlane * move * grow * turn * toPlane;
}

// ---- form ---------------------------------------------------------------------------------------------------------------

bool isRole(const std::string& word)
{
    const std::string w = lower(word);
    return w == "entrance" || w == "development" || w == "climax" || w == "return";
}

namespace {

std::string roleWord(const std::string& w0)
{
    const std::string w = lower(trim(w0));
    if (w == "entry" || w == "intro" || w == "introduction" || w == "exposition") return "entrance";
    if (w == "develop" || w == "episode" || w == "transition") return "development";
    if (w == "peak" || w == "high") return "climax";
    if (w == "recapitulation" || w == "reprise" || w == "coda") return "return";
    return w;
}

}  // namespace

bool parseSections(const std::string& text, std::vector<Section>& out, std::string& why)
{
    out.clear();
    if (looksJson(text)) {
        const auto j = json::parse(text, &why);
        if (!j) return why = tr("Sections: the JSON does not read (%1).", why), false;
        std::vector<const json::Value*> items;
        if (j->isArray())
            for (const json::Value& v : j->items) items.push_back(&v);
        else
            items.push_back(&*j);
        for (const json::Value* v : items) {
            if (!v->isObject() || !v->get("start")) return why = tr("Sections: each JSON item is an object with label, start and length."), false;
            Section s;
            s.label = v->str("label", v->str("name"));
            s.start = v->num("start");
            s.length = v->num("length", v->num("duration"));
            if (!(s.length > 0) && v->get("end")) s.length = v->num("end") - s.start;  // card 64D: read_music op=form's sections
            s.role = roleWord(v->str("role"));
            s.intensity = v->num("intensity", -1);
            out.push_back(s);
        }
    } else {
        for (const auto& words : entries(text)) {
            Section s;
            std::vector<std::string> plain;
            for (const std::string& w : words) {
                std::string k, v;
                double d = 0;
                if (keyValue(w, k, v)) {
                    if (k == "label" || k == "name") s.label = v;
                    else if (k == "start" && readNumber(v, d)) s.start = d;
                    else if ((k == "length" || k == "duration") && readNumber(v, d)) s.length = d;
                    else if (k == "role") s.role = roleWord(v);
                    else if (k == "intensity" && readNumber(v, d)) s.intensity = d;
                    else return why = tr("Sections: \"%1\" is not label, start, length, role or intensity.", w), false;
                } else {
                    plain.push_back(w);
                }
            }
            if (plain.size() < 3 && s.length <= 0)
                return why = tr("Sections: write each as label start length [role] (\"%1\").", words.front()), false;
            for (size_t i = 0; i < plain.size(); ++i) {
                double d = 0;
                if (i == 0) s.label = plain[i];
                else if (i == 1 || i == 2) {
                    if (!readNumber(plain[i], d)) return why = tr("Sections: write each as label start length [role] (\"%1\").", plain[i]), false;
                    (i == 1 ? s.start : s.length) = d;
                } else if (i == 3) {
                    s.role = roleWord(plain[i]);
                } else {
                    return why = tr("Sections: write each as label start length [role] (\"%1\").", plain[i]), false;
                }
            }
            out.push_back(s);
        }
    }
    for (const Section& s : out) {
        if (!(s.length > 0)) return why = tr("Sections: section \"%1\" needs a length above 0.", s.label), false;
        if (!s.role.empty() && !isRole(s.role)) return why = tr("Sections: \"%1\" is not a role (entrance, development, climax, return).", s.role), false;
    }
    if (out.empty()) return why = tr("Give the form's sections: label start length [role], one a line."), false;
    return true;
}

namespace {

std::string two(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", v);
    return buf;
}

}  // namespace

void assignRoles(std::vector<Section>& s, std::string* why)
{
    const size_t n = s.size();
    if (why) why->clear();
    if (n == 0) return;
    bool hasClimax = false, known = true;
    for (const Section& x : s) hasClimax = hasClimax || x.role == "climax", known = known && x.intensity >= 0;
    if (s[0].role.empty()) s[0].role = "entrance";
    if (n == 1) {
        if (why) *why = "one section: no climax to place";
        return;
    }
    if (hasClimax) {
        if (why) *why = "the climax as given";
    } else if (known) {
        // The most intense section after the first (of the middle ones the later on a tie; the last only when it is
        // above them all, so a piece that ends as intense as its middle keeps its return), when it stands a tenth above
        // the first.
        size_t best = 0;
        double bestV = -1e300;
        for (size_t i = 1; i < n; ++i) {
            if (!s[i].role.empty()) continue;
            if (i + 1 < n ? s[i].intensity >= bestV - 1e-12 : s[i].intensity > bestV + 1e-9) bestV = s[i].intensity, best = i;
        }
        const std::string first = s[0].label.empty() ? std::string("the first section") : s[0].label;
        if (best && bestV >= 1.1 * s[0].intensity - 1e-12 && bestV > 1e-12) {
            s[best].role = "climax";
            if (why)
                *why = "the climax is " + (s[best].label.empty() ? "section " + std::to_string(best + 1) : s[best].label) + ", the most intense section (" + two(bestV) +
                       "; " + first + " opens at " + two(s[0].intensity) + ")";
        } else if (why) {
            double top = s[0].intensity;
            for (const Section& x : s) top = std::max(top, x.intensity);
            double low = top;
            for (const Section& x : s) low = std::min(low, x.intensity);
            if (top - low < 0.1 * std::max(top, 1e-12)) *why = "no climax: the sections are evenly intense (" + two(low) + " to " + two(top) + ")";
            else
                *why = "no climax: the opening " + first + " (" + two(s[0].intensity) + ") is as intense as anything after it (" + two(std::max(bestV, 0.0)) +
                       " at most): the piece peaks where it starts";
        }
    } else if (n >= 3) {
        size_t best = 0;
        double bestV = -1e300;
        for (size_t i = 1; i + 1 < n; ++i) {
            if (!s[i].role.empty()) continue;
            if (s[i].length >= bestV - 1e-12) bestV = s[i].length, best = i;
        }
        if (best) s[best].role = "climax";
        if (why) *why = "intensities not known: the longest middle section taken as the climax";
    }
    if (s[n - 1].role.empty()) s[n - 1].role = "return";
    for (Section& x : s)
        if (x.role.empty()) x.role = "development";
}

std::vector<SectionMeasure> measureSections(const std::vector<Ev>& ev, const std::vector<Section>& s, std::vector<std::string>* used)
{
    std::vector<SectionMeasure> m(s.size());
    if (used) used->clear();
    int lo = 128, hi = -1;
    for (size_t i = 0; i < s.size(); ++i) {
        const double a = s[i].start, b = s[i].start + s[i].length;
        std::vector<int> pitches;
        double sounding = 0, loud = 0;
        for (const Ev& e : ev) {
            if (e.rest()) continue;
            const double over = std::min(e.start + e.duration, b) - std::max(e.start, a);
            if (over > 1e-7) sounding += over, loud += over * e.velocity;
            if (e.start >= a - 1e-7 && e.start < b - 1e-7) pitches.push_back(e.pitch);
        }
        m[i].notes = int(pitches.size());
        if (s[i].length > kEps) m[i].density = double(pitches.size()) / s[i].length, m[i].texture = sounding / s[i].length;
        m[i].loudness = sounding > kEps ? loud / sounding : 0;
        if (!pitches.empty()) {
            std::sort(pitches.begin(), pitches.end());
            lo = std::min(lo, pitches.front()), hi = std::max(hi, pitches.back());
            m[i].high = pitches[size_t(std::max(0.0, std::ceil(0.9 * double(pitches.size())) - 1))];
        }
    }
    double maxDensity = 0, maxTexture = 0;
    for (const SectionMeasure& x : m) maxDensity = std::max(maxDensity, x.density), maxTexture = std::max(maxTexture, x.texture);
    // Each measure on 0..1; those that differ between the sections holding notes by a tenth or more count.
    std::vector<std::vector<double>> v(4, std::vector<double>(s.size(), 0));
    for (size_t i = 0; i < s.size(); ++i) {
        if (!m[i].notes) continue;
        v[0][i] = maxDensity > kEps ? m[i].density / maxDensity : 0;
        v[1][i] = m[i].loudness / 127.0;
        v[2][i] = 0.5 + (double(m[i].high) - 0.5 * double(lo + hi)) / double(std::max(hi - lo, 24));
        v[3][i] = maxTexture > kEps ? m[i].texture / maxTexture : 0;
    }
    static const char* const names[4] = {"density", "loudness", "register", "texture"};
    std::vector<int> differ;
    for (int k = 0; k < 4; ++k) {
        double a = 1e300, b = -1e300;
        for (size_t i = 0; i < s.size(); ++i)
            if (m[i].notes) a = std::min(a, v[size_t(k)][i]), b = std::max(b, v[size_t(k)][i]);
        if (b - a >= 0.1 - 1e-12) differ.push_back(k);
    }
    if (used)
        for (int k : differ) used->push_back(names[k]);
    if (differ.empty()) differ = {0, 1, 2, 3};
    for (size_t i = 0; i < s.size(); ++i) {
        if (!m[i].notes) continue;
        double sum = 0;
        for (int k : differ) sum += v[size_t(k)][i];
        m[i].intensity = sum / double(differ.size());
    }
    return m;
}

void fillIntensities(const std::vector<Ev>& ev, std::vector<Section>& s)
{
    bool missing = false;
    for (const Section& x : s) missing = missing || x.intensity < 0;
    if (!missing) return;
    const std::vector<SectionMeasure> m = measureSections(ev, s);
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i].intensity < 0) s[i].intensity = m[i].intensity;
}

std::vector<double> intensityScale(const std::vector<Section>& s)
{
    double top = 0;
    for (const Section& x : s) {
        if (x.intensity < 0) return {};
        top = std::max(top, x.intensity);
    }
    // On 0..1 (intensities given in another unit: as shares of the largest), then by their differences: half the scale
    // apart or more fills the range, less stays round the middle.
    const double unit = std::max(1.0, top);
    double lo = 1e300, hi = -1e300;
    for (const Section& x : s) lo = std::min(lo, x.intensity / unit), hi = std::max(hi, x.intensity / unit);
    std::vector<double> t(s.size(), 0.5);
    for (size_t i = 0; i < s.size(); ++i) t[i] = std::clamp(0.5 + (s[i].intensity / unit - 0.5 * (lo + hi)) / std::max(hi - lo, 0.5), 0.0, 1.0);
    return t;
}

// ---- intervals -----------------------------------------------------------------------------------------------------------

void justRatio(int semitones, bool reduce, int& p, int& q)
{
    static const int P[13] = {1, 16, 9, 6, 5, 4, 45, 3, 8, 5, 9, 15, 2};
    static const int Q[13] = {1, 15, 8, 5, 4, 3, 32, 2, 5, 3, 5, 8, 1};
    int s = std::abs(semitones);
    int octaves = 0;
    while (s > 12) s -= 12, ++octaves;
    p = P[s];
    q = Q[s];
    if (!reduce)
        for (int i = 0; i < octaves; ++i) {
            if (q % 2 == 0) q /= 2;
            else p *= 2;
        }
}

bool intervalKindFromWord(const std::string& word, IntervalKind& out)
{
    const std::string w = lower(trim(word));
    if (w == "melodic" || w == "0") return out = IntervalKind::Melodic, true;
    if (w == "harmonic" || w == "1") return out = IntervalKind::Harmonic, true;
    if (w == "both" || w == "2") return out = IntervalKind::Both, true;
    return false;
}

std::vector<IntervalCount> intervalCounts(const std::vector<Ev>& ev, IntervalKind kind, bool reduce, std::vector<IntervalCount>* sequence)
{
    std::map<int, int> counts;
    auto count = [&](int semis) {
        int s = std::abs(semis);
        if (reduce)
            while (s > 12) s -= 12;
        ++counts[s];
        return s;
    };
    // Group the notes by part and voice, then by onset (a chord).
    std::map<std::pair<int, int>, std::vector<const Ev*>> voices;
    for (const Ev& e : ev)
        if (!e.rest()) voices[{e.part, e.voice}].push_back(&e);
    struct Step {
        double start;
        int semis;
    };
    std::vector<Step> steps;
    for (auto& [key, list] : voices) {
        std::stable_sort(list.begin(), list.end(), [](const Ev* a, const Ev* b) { return a->start < b->start - kEps; });
        int prevTop = -1;
        for (size_t i = 0; i < list.size();) {
            size_t j = i;
            int lo = list[i]->pitch, hi = list[i]->pitch;
            while (j < list.size() && std::abs(list[j]->start - list[i]->start) < 1e-7) lo = std::min(lo, list[j]->pitch), hi = std::max(hi, list[j]->pitch), ++j;
            if (kind != IntervalKind::Melodic)
                for (size_t k = i; k < j; ++k)
                    if (list[k]->pitch != lo) count(list[k]->pitch - lo);
            if (kind != IntervalKind::Harmonic && prevTop >= 0) {
                const int s = count(hi - prevTop);
                steps.push_back({list[i]->start, s});
            } else if (kind == IntervalKind::Harmonic && prevTop >= 0) {
                int s = std::abs(hi - prevTop);
                if (reduce)
                    while (s > 12) s -= 12;
                steps.push_back({list[i]->start, s});
            }
            prevTop = hi;
            i = j;
        }
    }
    std::vector<IntervalCount> out;
    for (const auto& [s, c] : counts) {
        IntervalCount x;
        x.semitones = s;
        x.count = c;
        justRatio(s, reduce, x.p, x.q);
        out.push_back(x);
    }
    std::stable_sort(out.begin(), out.end(), [](const IntervalCount& a, const IntervalCount& b) {
        if (a.count != b.count) return a.count > b.count;
        return a.semitones < b.semitones;
    });
    if (sequence) {
        std::stable_sort(steps.begin(), steps.end(), [](const Step& a, const Step& b) { return a.start < b.start - kEps; });
        sequence->clear();
        for (const Step& st : steps) {
            IntervalCount x;
            x.semitones = st.semis;
            x.count = 1;
            justRatio(st.semis, reduce, x.p, x.q);
            sequence->push_back(x);
        }
    }
    return out;
}

}  // namespace dn::music::map
