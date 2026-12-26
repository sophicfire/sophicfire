// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64C (docs/commands/batch64_music_space.md, "64C 映射节点"): the music-to-space mapping nodes (category Music, group
// Map). Each correspondence is one node with its own parameters, not a recipe; they read Read Music's events (card 64A:
// a point cloud whose points carry start, duration, pitch, velocity, part, voice, bar, beat) and change nothing upstream,
// so switching a mapping never reads the score again.
//   music.map_time        Time Layout: where time goes: a line, a curve, a spiral, a circle, the rows of a grid. Gives
//                         the events placed (their points moved, tangent / along / span / angle / radius / row added),
//                         which the nodes below then build on.
//   music.map_bays        Bars to Bays: time signature and bars as a column grid and a bay rhythm (3/4: three bays a
//                         bar, 4/4: four, 6/8: two), the downbeat and the secondary accent wider when asked.
//   music.map_solid_void  Notes and Rests: rests (or notes) as openings in a wall, one band a voice, part or pitch; the
//                         notes as solid pieces (mass and gap).
//   music.map_density     Density to Spacing: notes a beat in each bar (or window) as the spacing of members (a grille,
//                         fins, mullions): dense close, sparse open (or the other way).
//   music.map_pitch       Pitch to Size: one mass a note, its height (or depth) from its pitch.
//   music.map_velocity    Velocity to Thickness: one plate a note, its thickness and overhang from its velocity.
//   music.map_voice       Voices to Layers: each voice (or part) on its own layer, front to back or bottom to top.
//   music.map_motif       Motif Transforms: a base shape copied once an occurrence: inversion a mirror, retrograde a
//                         reversal, augmentation a larger copy, diminution a smaller, transposition a shift.
//   music.map_form        Form to Sequence: form sections as a spatial sequence of zones and masses (entrance,
//                         development, climax, return), along a line or a curve: a plan sequence.
//   music.map_ratio       Intervals to Ratios: the intervals as small whole-number ratios (a fifth 3:2), counted, as
//                         rectangles and as names the proportion nodes (card 48B) read.
// The arithmetic is in core/MusicMap.{h,cpp}.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

#include "core/CurveMath.h"
#include "core/MusicMap.h"
#include "core/SurfaceTools.h"
#include "core/ExtrudeSrf.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/ModelContent.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;
namespace mm = dn::music::map;

[[maybe_unused]] const char* const kMapWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Time Layout"),     QT_TRANSLATE_NOOP("DNURBS", "Bars to Bays"),       QT_TRANSLATE_NOOP("DNURBS", "Notes and Rests"),
    QT_TRANSLATE_NOOP("DNURBS", "Density to Spacing"), QT_TRANSLATE_NOOP("DNURBS", "Pitch to Size"),   QT_TRANSLATE_NOOP("DNURBS", "Velocity to Thickness"),
    QT_TRANSLATE_NOOP("DNURBS", "Voices to Layers"), QT_TRANSLATE_NOOP("DNURBS", "Motif Transforms"),  QT_TRANSLATE_NOOP("DNURBS", "Form to Sequence"),
    QT_TRANSLATE_NOOP("DNURBS", "Intervals to Ratios"), QT_TRANSLATE_NOOP("DNURBS", "Layout"),         QT_TRANSLATE_NOOP("DNURBS", "Beat Length"),
    QT_TRANSLATE_NOOP("DNURBS", "Growth"),          QT_TRANSLATE_NOOP("DNURBS", "Beats Per Turn"),     QT_TRANSLATE_NOOP("DNURBS", "Start Angle"),
    QT_TRANSLATE_NOOP("DNURBS", "Clockwise"),       QT_TRANSLATE_NOOP("DNURBS", "Beats Per Row"),      QT_TRANSLATE_NOOP("DNURBS", "Row Spacing"),
    QT_TRANSLATE_NOOP("DNURBS", "Rise"),            QT_TRANSLATE_NOOP("DNURBS", "Path"),               QT_TRANSLATE_NOOP("DNURBS", "Bar Points"),
    QT_TRANSLATE_NOOP("DNURBS", "Bars"),            QT_TRANSLATE_NOOP("DNURBS", "Meter"),              QT_TRANSLATE_NOOP("DNURBS", "Group"),
    QT_TRANSLATE_NOOP("DNURBS", "Bay Width"),       QT_TRANSLATE_NOOP("DNURBS", "Downbeat"),           QT_TRANSLATE_NOOP("DNURBS", "Secondary"),
    QT_TRANSLATE_NOOP("DNURBS", "Column"),          QT_TRANSLATE_NOOP("DNURBS", "Bays"),               QT_TRANSLATE_NOOP("DNURBS", "Columns"),
    QT_TRANSLATE_NOOP("DNURBS", "Widths"),          QT_TRANSLATE_NOOP("DNURBS", "Voids"),              QT_TRANSLATE_NOOP("DNURBS", "Rows"),
    QT_TRANSLATE_NOOP("DNURBS", "Band Height"),     QT_TRANSLATE_NOOP("DNURBS", "Opening"),            QT_TRANSLATE_NOOP("DNURBS", "Pitch Step"),
    QT_TRANSLATE_NOOP("DNURBS", "Mullion"),         QT_TRANSLATE_NOOP("DNURBS", "Merge"),              QT_TRANSLATE_NOOP("DNURBS", "Margin"),
    QT_TRANSLATE_NOOP("DNURBS", "Wall"),            QT_TRANSLATE_NOOP("DNURBS", "Openings"),           QT_TRANSLATE_NOOP("DNURBS", "Solids"),
    QT_TRANSLATE_NOOP("DNURBS", "Starts"),          QT_TRANSLATE_NOOP("DNURBS", "Lengths"),            QT_TRANSLATE_NOOP("DNURBS", "Window"),
    QT_TRANSLATE_NOOP("DNURBS", "Min Spacing"),     QT_TRANSLATE_NOOP("DNURBS", "Max Spacing"),        QT_TRANSLATE_NOOP("DNURBS", "Dense Is"),
    QT_TRANSLATE_NOOP("DNURBS", "Member Width"),    QT_TRANSLATE_NOOP("DNURBS", "Members"),            QT_TRANSLATE_NOOP("DNURBS", "Windows"),
    QT_TRANSLATE_NOOP("DNURBS", "Spacing"),         QT_TRANSLATE_NOOP("DNURBS", "Density"),            QT_TRANSLATE_NOOP("DNURBS", "Direction"),
    QT_TRANSLATE_NOOP("DNURBS", "Low"),             QT_TRANSLATE_NOOP("DNURBS", "High"),               QT_TRANSLATE_NOOP("DNURBS", "Min Size"),
    QT_TRANSLATE_NOOP("DNURBS", "Max Size"),        QT_TRANSLATE_NOOP("DNURBS", "Gap"),                QT_TRANSLATE_NOOP("DNURBS", "Chords"),
    QT_TRANSLATE_NOOP("DNURBS", "Masses"),          QT_TRANSLATE_NOOP("DNURBS", "Sizes"),              QT_TRANSLATE_NOOP("DNURBS", "Tops"),
    QT_TRANSLATE_NOOP("DNURBS", "Min Thickness"),   QT_TRANSLATE_NOOP("DNURBS", "Max Thickness"),      QT_TRANSLATE_NOOP("DNURBS", "Min Overhang"),
    QT_TRANSLATE_NOOP("DNURBS", "Max Overhang"),    QT_TRANSLATE_NOOP("DNURBS", "Range"),              QT_TRANSLATE_NOOP("DNURBS", "Plates"),
    QT_TRANSLATE_NOOP("DNURBS", "Thicknesses"),     QT_TRANSLATE_NOOP("DNURBS", "Overhangs"),          QT_TRANSLATE_NOOP("DNURBS", "By"),
    QT_TRANSLATE_NOOP("DNURBS", "Order"),           QT_TRANSLATE_NOOP("DNURBS", "Layers"),             QT_TRANSLATE_NOOP("DNURBS", "Planes"),
    QT_TRANSLATE_NOOP("DNURBS", "Shape"),           QT_TRANSLATE_NOOP("DNURBS", "Occurrences"),        QT_TRANSLATE_NOOP("DNURBS", "Base Length"),
    QT_TRANSLATE_NOOP("DNURBS", "Factor"),          QT_TRANSLATE_NOOP("DNURBS", "Shapes"),             QT_TRANSLATE_NOOP("DNURBS", "Relations"),
    QT_TRANSLATE_NOOP("DNURBS", "Sections"),        QT_TRANSLATE_NOOP("DNURBS", "Roles"),              QT_TRANSLATE_NOOP("DNURBS", "Zones"),
    QT_TRANSLATE_NOOP("DNURBS", "Labels"),          QT_TRANSLATE_NOOP("DNURBS", "Intervals"),          QT_TRANSLATE_NOOP("DNURBS", "Compound"),
    QT_TRANSLATE_NOOP("DNURBS", "Unit"),            QT_TRANSLATE_NOOP("DNURBS", "Top"),                QT_TRANSLATE_NOOP("DNURBS", "Ratios"),
    QT_TRANSLATE_NOOP("DNURBS", "Values"),          QT_TRANSLATE_NOOP("DNURBS", "Counts"),             QT_TRANSLATE_NOOP("DNURBS", "Systems"),
    QT_TRANSLATE_NOOP("DNURBS", "Rectangles")};

constexpr double kTiny = 1e-9;

const ON_Plane& frontPlane()
{
    static const ON_Plane p(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
    return p;
}

ON_Plane planeIn(const Data& d, const ON_Plane& fallback)
{
    ON_Plane p = d.empty() ? fallback : planeOf(d);
    return p.IsValid() ? p : fallback;
}

Port listOut(const char* name, Type t)
{
    Port p = out(name, t);
    p.list = true;
    return p;
}

Port multiline(Port p)
{
    p.multiline = true;
    return p;
}

std::string lowerWord(const Data& d)
{
    std::string s = words(d);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    s.erase(0, a);
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::pair<std::string, std::string>> choicesOf(std::initializer_list<const char*> list)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const char* c : list) out.push_back({c, c});
    return out;
}

Port pick(Port p, std::initializer_list<const char*> list)
{
    const auto c = choicesOf(list);
    p.choices = [c] { return c; };
    return p;
}

// ---- reading Read Music's events ------------------------------------------------------------------------------------------

struct Events {
    GeomPtr geom;
    AttrPtr attrs;
    std::vector<mm::Ev> ev;
    std::vector<ON_3dPoint> pts;
    // Placed by Time Layout (or Voices to Layers): each event's point, the way time runs there, its span.
    bool placed = false;
    std::vector<ON_3dVector> tangent;
    std::vector<double> span;
};

bool readEvents(const Data& d, Events& out, std::string& error)
{
    const Value* gv = d.empty() ? nullptr : &d[0];
    const auto* g = gv ? gv->asGeometry() : nullptr;
    const AttrPtr have = g && *g ? attributesOf(*g) : nullptr;
    const auto* cloud = g && *g ? ON_PointCloud::Cast(bareGeometry(*g).get()) : nullptr;
    const Column* cStart = have ? have->find("start") : nullptr;
    const Column* cDur = have ? have->find("duration") : nullptr;
    const Column* cPitch = have ? have->find("pitch") : nullptr;
    const Column* cPart = have ? have->find("part") : nullptr;
    const Column* cVoice = have ? have->find("voice") : nullptr;
    const Column* cBar = have ? have->find("bar") : nullptr;
    if (!cloud || !cStart || !cPitch || !cPart || !cVoice || !cBar || !cDur)
        return error = tr("Events takes Read Music's Events (a point cloud carrying start, duration, pitch, part, voice and bar)."), false;
    const Column* cVel = have->find("velocity");
    const Column* cBeat = have->find("beat");
    const Column* cRest = have->find("rest");
    const Column* cTan = have->find("tangent");
    const Column* cSpan = have->find("span");
    out.geom = *g;
    out.attrs = have;
    const size_t n = std::min(size_t(cloud->m_P.Count()), cStart->size());
    out.placed = cTan && cTan->type == AType::Vector && cSpan && cTan->size() >= n && cSpan->size() >= n;
    for (size_t i = 0; i < n; ++i) {
        mm::Ev e;
        e.start = cStart->numberAt(i);
        e.duration = cDur->numberAt(i);
        e.pitch = int(cPitch->numberAt(i));
        if (cRest && cRest->isGroup() && cRest->flag[i]) e.pitch = -1;
        e.velocity = cVel ? int(cVel->numberAt(i)) : 80;
        e.part = int(cPart->numberAt(i));
        e.voice = int(cVoice->numberAt(i));
        e.bar = int(cBar->numberAt(i));
        e.beat = cBeat ? cBeat->numberAt(i) : 0;
        out.ev.push_back(e);
        out.pts.push_back(cloud->m_P[int(i)]);
        if (out.placed) {
            out.tangent.push_back(cTan->vec[i]);
            out.span.push_back(cSpan->numberAt(i));
        }
    }
    return true;
}

// Each event's frame: where it starts, the way time runs (x), across it in the plane (s), the plane's normal (n), and how
// far it runs. Placed events keep their own; raw ones lie on the plane's x axis, a beat `beatLength` long.
struct Frame {
    ON_3dPoint o;
    ON_3dVector x, s, n;
    double span = 0;
};

Frame frameOf(const Events& e, size_t i, const ON_Plane& plane, double beatLength)
{
    Frame f;
    f.n = plane.zaxis;
    if (e.placed) {
        f.o = e.pts[i];
        f.x = e.tangent[i];
        f.span = e.span[i];
    } else {
        f.o = plane.PointAt(e.ev[i].start * beatLength, 0);
        f.x = plane.xaxis;
        f.span = e.ev[i].duration * beatLength;
    }
    f.x = f.x - (f.x * f.n) * f.n;  // into the plane
    if (!f.x.Unitize()) f.x = plane.xaxis;
    f.s = ON_CrossProduct(f.n, f.x);
    f.s.Unitize();
    return f;
}

std::unique_ptr<ON_Brep> boxOf(const Frame& f, double x0, double x1, double s0, double s1, double n0, double n1)
{
    if (!(x1 - x0 > kTiny && s1 - s0 > kTiny && n1 - n0 > kTiny)) return nullptr;
    auto P = [&](double a, double b, double h) { return f.o + a * f.x + b * f.s + h * f.n; };
    ON_3dPoint c[8] = {P(x0, s0, n0), P(x1, s0, n0), P(x1, s1, n0), P(x0, s1, n0), P(x0, s0, n1), P(x1, s0, n1), P(x1, s1, n1), P(x0, s1, n1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

std::unique_ptr<ON_Curve> rectOf(const ON_Plane& pl, double x0, double x1, double y0, double y1)
{
    ON_Polyline p;
    p.Append(pl.PointAt(x0, y0));
    p.Append(pl.PointAt(x1, y0));
    p.Append(pl.PointAt(x1, y1));
    p.Append(pl.PointAt(x0, y1));
    p.Append(pl.PointAt(x0, y0));
    return std::make_unique<ON_PolylineCurve>(p);
}

// A geometry carrying whole-object attributes (Detail: one value each).
Value tagged(std::unique_ptr<ON_Geometry> g, const std::vector<std::pair<std::string, Value>>& fields)
{
    auto attrs = std::make_shared<Attributes>();
    for (const auto& [k, v] : fields) {
        AType t = AType::Text;
        if (v.asNumber()) t = AType::Number;
        else if (v.asInteger()) t = AType::Integer;
        attrs->columns.push_back(makeColumn(k, Domain::Detail, t, 1, &v));
    }
    return Value::geometry(withAttributes(GeomPtr(g.release()), attrs));
}

std::vector<std::pair<std::string, Value>> eventFields(const mm::Ev& e)
{
    return {{"start", Value::number(e.start)}, {"duration", Value::number(e.duration)}, {"pitch", Value::integer(e.pitch)},
            {"velocity", Value::integer(e.velocity)}, {"part", Value::integer(e.part)}, {"voice", Value::integer(e.voice)},
            {"bar", Value::integer(e.bar)}};
}

// The events' point cloud moved to `pts`, its attributes kept and these columns added (or replaced).
Value placedCloud(const Events& e, const std::vector<ON_3dPoint>& pts, const std::vector<ColumnPtr>& add)
{
    auto cloud = std::make_unique<ON_PointCloud>();
    cloud->m_P.Reserve(int(pts.size()));
    for (const ON_3dPoint& p : pts) cloud->m_P.Append(p);
    cloud->BoundingBox();
    AttrPtr a = e.attrs ? e.attrs : std::make_shared<Attributes>();
    for (const ColumnPtr& c : add) a = a->with(c);
    return Value::geometry(withAttributes(GeomPtr(cloud.release()), a));
}

// The bars from Read Music's Bars (start, length, numerator, denominator); empty when not given.
bool readBars(const Data& d, std::vector<mm::BarIn>& out, std::string& error)
{
    out.clear();
    if (d.empty() || d[0].empty()) return true;
    const auto* g = d[0].asGeometry();
    const AttrPtr have = g && *g ? attributesOf(*g) : nullptr;
    const Column* cStart = have ? have->find("start") : nullptr;
    const Column* cLen = have ? have->find("length") : nullptr;
    const Column* cNum = have ? have->find("numerator") : nullptr;
    const Column* cDen = have ? have->find("denominator") : nullptr;
    if (!cStart || !cLen || !cNum || !cDen || cStart->domain != Domain::Point)
        return error = tr("Bars takes Read Music's Bars (a point cloud carrying start, length, numerator and denominator)."), false;
    for (size_t i = 0; i < cStart->size(); ++i) {
        mm::BarIn b;
        b.start = cStart->numberAt(i);
        b.length = cLen->numberAt(i);
        b.numerator = int(cNum->numberAt(i));
        b.denominator = int(cDen->numberAt(i));
        if (b.length > kTiny) out.push_back(b);
    }
    return true;
}

bool positive(double v, const char* what, std::string& error)
{
    if (std::isfinite(v) && v > 0 && v < 1e12) return true;
    error = tr("%1 must be above 0.", tr(what));
    return false;
}

bool notNegative(double v, const char* what, std::string& error)
{
    if (std::isfinite(v) && v >= 0 && v < 1e12) return true;
    error = tr("%1 must not be below 0.", tr(what));
    return false;
}

// ---- Time Layout -------------------------------------------------------------------------------------------------------------

NodeKind timeKind()
{
    NodeKind k = kind("music.map_time", "Time Layout", "Music");
    k.group = "Map";
    k.inputs = {in("Events", Type::Geometry),
                pick(in("Layout", Type::Text, text("line")), {"line", "curve", "spiral", "circle", "grid"}),
                in("Plane", Type::Plane, plane(ON_xy_plane)),
                in("Beat Length", Type::Number, num(1000)),
                maybe(in("Curve", Type::Geometry)),
                in("Radius", Type::Number, num(5000)),
                in("Growth", Type::Number, num(2000)),
                in("Beats Per Turn", Type::Number, num(0)),
                in("Start Angle", Type::Number, num(90)),
                in("Clockwise", Type::Boolean, boolean(false)),
                in("Beats Per Row", Type::Number, num(0)),
                in("Row Spacing", Type::Number, num(2000)),
                in("Rise", Type::Number, num(0))};
    k.outputs = {out("Events", Type::Geometry), out("Path", Type::Geometry), listOut("Bar Points", Type::Point), out("Count", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        Events e;
        if (!readEvents(a.in[0], e, error)) return false;
        mm::LayoutSpec s;
        if (!mm::layoutFromWord(words(a.in[1]), s.layout)) return error = tr("Layout is line, curve, spiral, circle or grid."), false;
        const ON_Plane pl = planeIn(a.in[2], ON_xy_plane);
        s.beatLength = number(a.in[3]);
        s.radius = number(a.in[5]);
        s.growth = number(a.in[6]);
        s.beatsPerTurn = number(a.in[7]);
        s.startAngle = number(a.in[8]);
        s.clockwise = yes(a.in[9]);
        s.beatsPerRow = number(a.in[10]);
        s.rowSpacing = number(a.in[11]);
        const double rise = number(a.in[12]);
        for (double v : {s.radius, s.growth, s.beatsPerTurn, s.startAngle, s.beatsPerRow, s.rowSpacing, rise})
            if (!finite(v, error)) return false;
        const ON_Curve* curve = s.layout == mm::Layout::Curve ? curveOf(a.in[4]) : nullptr;
        if (s.layout == mm::Layout::Curve && !curve) return error = tr("Layout curve: give a Curve for time to run along."), false;
        if (s.layout == mm::Layout::Curve ? !notNegative(s.beatLength, "Beat Length", error) : !positive(s.beatLength, "Beat Length", error)) return false;
        if ((s.layout == mm::Layout::Circle || s.layout == mm::Layout::Spiral) && !positive(s.radius, "Radius", error)) return false;
        double end = 0;
        int lowest = 1000;
        for (const mm::Ev& v : e.ev) {
            end = std::max(end, v.start + v.duration);
            if (!v.rest()) lowest = std::min(lowest, v.pitch);
        }
        s.length = end;
        // A curve: arc length; Beat Length 0 fits the piece to it.
        double curveLen = 0;
        ArcLengthTable table;
        if (curve) {
            curveLen = arcLength(*curve, curve->Domain().Min(), curve->Domain().Max());
            if (!(curveLen > kTiny)) return error = tr("Layout curve: the Curve has no length."), false;
            table = arcLengthTable(*curve);
        }
        if (curve && !(s.beatLength > 0)) s.beatLength = end > kTiny ? curveLen / end : 1;
        bool beyond = false;
        auto onCurve = [&](double along, ON_3dPoint& p, ON_3dVector& t) {
            if (along > curveLen + 1e-9) beyond = true;
            const double param = parametersAtLengths(*curve, table, {std::clamp(along, 0.0, curveLen)}).front();
            p = curve->PointAt(param);
            t = curve->TangentAt(param);
        };
        const size_t n = e.ev.size();
        std::vector<ON_3dPoint> pts(n);
        auto angle = makeColumn("angle", Domain::Point, AType::Number, n);
        auto radius = makeColumn("radius", Domain::Point, AType::Number, n);
        auto row = makeColumn("row", Domain::Point, AType::Integer, n);
        auto along = makeColumn("along", Domain::Point, AType::Number, n);
        auto span = makeColumn("span", Domain::Point, AType::Number, n);
        auto tangent = makeColumn("tangent", Domain::Point, AType::Vector, n);
        for (size_t i = 0; i < n; ++i) {
            const mm::Place p = mm::place(s, e.ev[i]);
            ON_3dPoint at;
            ON_3dVector t;
            if (curve) {
                onCurve(p.along, at, t);
            } else {
                at = pl.PointAt(p.x, p.y);
                t = p.tx * pl.xaxis + p.ty * pl.yaxis;
            }
            if (rise != 0 && !e.ev[i].rest()) at += pl.zaxis * (rise * (e.ev[i].pitch - lowest));
            pts[i] = at;
            angle->num[i] = p.angle;
            radius->num[i] = p.radius;
            row->ints[i] = p.row;
            along->num[i] = p.along;
            span->num[i] = p.span;
            tangent->vec[i] = t;
        }
        if (beyond) a.warnings.push_back(tr("The piece runs past the Curve's end; the events beyond it sit at its end (Beat Length 0 fits the piece to the curve)."));
        a.out[0].push_back(placedCloud(e, pts, {angle, radius, row, along, span, tangent}));
        // The way time runs, drawn.
        switch (s.layout) {
        case mm::Layout::Line:
            a.out[1].push_back(geometry(std::make_unique<ON_LineCurve>(ON_Line(pl.origin, pl.PointAt(end * s.beatLength, 0)))));
            break;
        case mm::Layout::Curve:
            a.out[1].push_back(geometry(std::unique_ptr<ON_Geometry>(curve->Duplicate())));
            break;
        case mm::Layout::Grid: {
            int rows = 0;
            double width = 0;
            for (const mm::Ev& v : e.ev) {
                const mm::Place p = mm::place(s, v);
                rows = std::max(rows, p.row + 1);
                width = std::max(width, p.x + p.span);
            }
            for (int r = 0; r < rows; ++r)
                a.out[1].push_back(geometry(std::make_unique<ON_LineCurve>(ON_Line(pl.PointAt(0, -r * s.rowSpacing), pl.PointAt(width, -r * s.rowSpacing)))));
            break;
        }
        case mm::Layout::Circle:
        case mm::Layout::Spiral: {
            ON_Polyline poly;
            const int steps = std::clamp(int(std::ceil(end / mm::beatsPerTurn(s) * 128)), 16, 20000);
            for (int i = 0; i <= steps; ++i) {
                mm::Ev v;
                v.start = end * i / steps;
                const mm::Place p = mm::place(s, v);
                poly.Append(pl.PointAt(p.x, p.y));
            }
            a.out[1].push_back(geometry(std::make_unique<ON_PolylineCurve>(poly)));
            break;
        }
        }
        // Where each bar starts.
        std::map<int, mm::Ev> bars;
        for (const mm::Ev& v : e.ev) {
            mm::Ev b = v;
            b.start = v.start - v.beat;
            b.beat = 0;
            b.duration = 0;
            bars.emplace(v.bar, b);
        }
        for (const auto& [no, b] : bars) {
            const mm::Place p = mm::place(s, b);
            ON_3dPoint at;
            ON_3dVector t;
            if (curve) onCurve(p.along, at, t);
            else at = pl.PointAt(p.x, p.y);
            a.out[2].push_back(Value::point(at));
        }
        a.out[3].push_back(Value::integer((long long)n));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Where time goes: Read Music's events placed along a line, a curve, a spiral, a circle or the rows of a grid (a bar a row), Beat Length a beat; a circle or spiral turn takes Beats Per Turn (0: the circle holds the piece, a spiral turn 16 beats), beat 0 at Start Angle. The points carry tangent, along, span, angle, radius and row, which Pitch to Size, Velocity to Thickness and Voices to Layers build on; Rise lifts each note by its pitch along the plane's normal"));
    return k;
}

// ---- Bars to Bays --------------------------------------------------------------------------------------------------------------

NodeKind baysKind()
{
    NodeKind k = kind("music.map_bays", "Bars to Bays", "Music");
    k.group = "Map";
    k.inputs = {maybe(in("Bars", Type::Geometry)),
                in("Meter", Type::Text, text("")),
                in("Plane", Type::Plane, plane(frontPlane())),
                in("Beat Length", Type::Number, num(1000)),
                pick(in("Group", Type::Text, text("pulse")), {"pulse", "beat", "bar"}),
                in("Bay Width", Type::Number, num(0)),
                in("Downbeat", Type::Number, num(1)),
                in("Secondary", Type::Number, num(1)),
                in("Height", Type::Number, num(4000)),
                in("Column", Type::Number, num(0))};
    k.outputs = {listOut("Bays", Type::Geometry), listOut("Columns", Type::Geometry), listOut("Widths", Type::Number), out("Count", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<mm::BarIn> bars;
        if (!readBars(a.in[0], bars, error)) return false;
        if (bars.empty() && !mm::parseMeter(words(a.in[1]), bars, error)) return false;
        mm::BaySpec s;
        if (!mm::bayGroupFromWord(words(a.in[4]), s.group)) return error = tr("Group is pulse, beat or bar."), false;
        const ON_Plane pl = planeIn(a.in[2], frontPlane());
        s.beatLength = number(a.in[3]);
        s.bayWidth = number(a.in[5]);
        s.downbeat = number(a.in[6]);
        s.secondary = number(a.in[7]);
        const double h = number(a.in[8]), col = number(a.in[9]);
        if (!positive(s.beatLength, "Beat Length", error) || !notNegative(s.bayWidth, "Bay Width", error) || !positive(s.downbeat, "Downbeat", error) ||
            !positive(s.secondary, "Secondary", error) || !positive(h, "Height", error) || !notNegative(col, "Column", error))
            return false;
        const std::vector<mm::Bay> bays = mm::bays(bars, s);
        if (bays.size() > 100000) return error = tr("%1 bays are too many.", (long long)bays.size()), false;
        for (const mm::Bay& b : bays) {
            a.out[0].push_back(tagged(rectOf(pl, b.x0, b.x1, 0, h), {{"bar", Value::integer(b.bar)}, {"in_bar", Value::integer(b.inBar)},
                                                                     {"bays_in_bar", Value::integer(b.count)}, {"start", Value::number(b.start)},
                                                                     {"length", Value::number(b.length)}, {"width", Value::number(b.x1 - b.x0)},
                                                                     {"strong", Value::integer(b.downbeat ? 2 : b.secondary ? 1 : 0)}}));
            a.out[2].push_back(Value::number(b.x1 - b.x0));
        }
        // A column at every bay line: the bar lines marked (bar_line 1).
        Frame f;
        f.o = pl.origin, f.x = pl.xaxis, f.s = pl.yaxis, f.n = pl.zaxis;
        for (size_t i = 0; i <= bays.size() && !bays.empty(); ++i) {
            const double x = i < bays.size() ? bays[i].x0 : bays.back().x1;
            const bool barLine = i == bays.size() || bays[i].inBar == 0;
            const int bar = i < bays.size() ? bays[i].bar : bays.back().bar + 1;
            std::unique_ptr<ON_Geometry> g;
            if (col > 0) g = boxOf(f, x - col / 2, x + col / 2, 0, h, -col / 2, col / 2);
            else g = std::make_unique<ON_LineCurve>(ON_Line(pl.PointAt(x, 0), pl.PointAt(x, h)));
            if (g) a.out[1].push_back(tagged(std::move(g), {{"bar_line", Value::integer(barLine ? 1 : 0)}, {"bar", Value::integer(bar)}}));
        }
        a.out[3].push_back(Value::integer((long long)bays.size()));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Time signature and bars as a column grid: Read Music's Bars (or Meter, 4/4*2) cut into bays, one a beat as it is felt (Group pulse: 3/4 three, 4/4 four, 6/8 two; beat: one a written beat; bar: one a bar), a bay a beat's Beat Length wide (or Bay Width), the downbeat's bay and the secondary accent's (4/4's third beat) times Downbeat and Secondary; columns at every bay line, the bar lines marked bar_line"));
    return k;
}

// ---- Notes and Rests (solid and void) ---------------------------------------------------------------------------------------------

NodeKind solidVoidKind()
{
    NodeKind k = kind("music.map_solid_void", "Notes and Rests", "Music");
    k.group = "Map";
    k.inputs = {in("Events", Type::Geometry),
                in("Plane", Type::Plane, plane(frontPlane())),
                in("Beat Length", Type::Number, num(1000)),
                pick(in("Voids", Type::Text, text("rests")), {"rests", "notes"}),
                pick(in("Rows", Type::Text, text("voice")), {"voice", "part", "pitch", "one"}),
                in("Band Height", Type::Number, num(3000)),
                in("Opening", Type::Number, num(0.6)),
                in("Pitch Step", Type::Number, num(300)),
                in("Mullion", Type::Number, num(0)),
                in("Merge", Type::Boolean, boolean(true)),
                in("Margin", Type::Number, num(1000)),
                in("Thickness", Type::Number, num(300))};
    k.outputs = {out("Wall", Type::Geometry), listOut("Openings", Type::Geometry), listOut("Solids", Type::Geometry), out("Count", Type::Integer),
                 listOut("Starts", Type::Number), listOut("Lengths", Type::Number)};
    // 2026-12-23: the wall is the result; the openings' outlines and the blocks lie in it. They are set aside: given
    // downstream and baked when asked for by name (out=Openings), not drawn or baked with the wall.
    k.outputs[1].aside = k.outputs[2].aside = true;
    k.run = [](RunArgs& a, std::string& error) {
        Events e;
        if (!readEvents(a.in[0], e, error)) return false;
        const ON_Plane pl = planeIn(a.in[1], frontPlane());
        mm::VoidSpec s;
        s.beatLength = number(a.in[2]);
        const std::string voids = lowerWord(a.in[3]), rows = lowerWord(a.in[4]);
        if (voids != "rests" && voids != "notes") return error = tr("Voids is rests or notes."), false;
        if (rows != "voice" && rows != "part" && rows != "pitch" && rows != "one") return error = tr("Rows is voice, part, pitch or one."), false;
        s.restsAreVoid = voids == "rests";
        const double band = number(a.in[5]), opening = number(a.in[6]), step = number(a.in[7]), margin = number(a.in[10]), thick = number(a.in[11]);
        s.mullion = number(a.in[8]);
        s.merge = yes(a.in[9]);
        if (!positive(s.beatLength, "Beat Length", error) || !positive(band, "Band Height", error) || !positive(opening, "Opening", error) ||
            !positive(step, "Pitch Step", error) || !notNegative(s.mullion, "Mullion", error) || !notNegative(margin, "Margin", error) ||
            !notNegative(thick, "Thickness", error))
            return false;
        if (opening > 1) return error = tr("Opening is the share of a band an opening takes, above 0 and at most 1."), false;
        // 2026-12-23: Margin 0 is a wall exactly as long as the piece and as high as its bands (to stand on a mass's
        // face). An opening on its very edge (a rest at the start or the end) is a notch in the outline.
        const bool flush = margin < 1e-9;
        if (flush && opening > 1 - 1e-9)
            return error = tr("Margin 0 needs an Opening under 1: an opening as high as its band would cut the wall's top or bottom edge."), false;
        if (rows == "pitch" && s.restsAreVoid)
            return error = tr("Rows pitch places notes by their pitch: use it with Voids notes (a rest has no pitch)."), false;
        // Rows: each voice (part, or the one band) a band, the first at the top; by pitch: one band a semitone step.
        const size_t n = e.ev.size();
        std::vector<int> rowOf(n, 0);
        std::map<std::pair<int, int>, int> keys;
        int lo = 1000, hi = -1;
        for (const mm::Ev& v : e.ev)
            if (!v.rest()) lo = std::min(lo, v.pitch), hi = std::max(hi, v.pitch);
        if (rows == "voice" || rows == "part")
            for (const mm::Ev& v : e.ev) keys.emplace(std::make_pair(v.part, rows == "voice" ? v.voice : 0), 0);
        int r = 0;
        for (auto& [key, row] : keys) row = r++;
        for (size_t i = 0; i < n; ++i) {
            const mm::Ev& v = e.ev[i];
            if (rows == "voice" || rows == "part") rowOf[i] = keys[{v.part, rows == "voice" ? v.voice : 0}];
            else if (rows == "pitch") rowOf[i] = v.rest() ? -1 : v.pitch - lo;
        }
        const int bandsCount = rows == "pitch" ? (hi >= lo ? hi - lo + 1 : 1) : rows == "one" ? 1 : std::max(1, int(keys.size()));
        // Band b's bottom and top (a band its own height; by pitch: a band a semitone, Pitch Step tall). An opening takes
        // Opening of its band, centred, so openings a semitone apart never overlap.
        const double bandH = rows == "pitch" ? step : band;
        const double openH = opening * bandH;
        const double contentH = bandsCount * bandH;
        auto openingY = [&](int row) {
            if (rows == "pitch") return std::make_pair(row * step + 0.5 * (step - openH), row * step + 0.5 * (step + openH));
            const double top = contentH - row * bandH;  // row 0 at the top
            const double mid = top - 0.5 * bandH;
            return std::make_pair(mid - 0.5 * openH, mid + 0.5 * openH);
        };
        double end = 0;
        for (const mm::Ev& v : e.ev) end = std::max(end, v.start + v.duration);
        const std::vector<mm::Opening> ops = mm::openings(e.ev, rowOf, s);
        std::vector<std::unique_ptr<ON_Curve>> holes;
        const double wallLength = end * s.beatLength, edge = 1e-6 * std::max(1.0, wallLength);
        struct Notch {
            double x, y0, y1;  // how far in it reaches, and its bottom and top
        };
        std::vector<Notch> notchLeft, notchRight;
        int spanning = 0;
        for (const mm::Opening& o : ops) {
            const auto [y0, y1] = openingY(o.row);
            const mm::Ev& first = e.ev[o.events.front()];
            auto fields = eventFields(first);
            fields.push_back({"row", Value::integer(o.row)});
            fields.push_back({"length", Value::number(o.length)});
            fields.push_back({"events", Value::integer((long long)o.events.size())});
            auto rect = rectOf(pl, o.x0, o.x1, y0 + margin, y1 + margin);
            a.out[1].push_back(tagged(std::unique_ptr<ON_Geometry>(rect->Duplicate()), fields));
            a.out[4].push_back(Value::number(o.start));
            a.out[5].push_back(Value::number(o.length));
            const bool atLeft = flush && o.x0 <= edge, atRight = flush && o.x1 >= wallLength - edge;
            if (atLeft && atRight) ++spanning;
            else if (atLeft) notchLeft.push_back({o.x1, y0, y1});
            else if (atRight) notchRight.push_back({o.x0, y0, y1});
            else holes.push_back(std::move(rect));
        }
        if (spanning) a.warnings.push_back(tr("%1 openings run the wall's whole length and were left out of it (Margin 0).", (long long)spanning));
        // 2026-12-23: openings too small for the wall read as perforation, not as a rhythm (BWV 846 whole at a beat 1000:
        // 250 wide on 128 m). Said, with what changes it; nothing is changed.
        {
            double least = 1e300;
            for (const mm::Opening& o : ops) least = std::min(least, o.x1 - o.x0);
            auto whole = [](double v) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%.0f", v);
                return std::string(buf);
            };
            if (!ops.empty() && least > 0 && least * 150 < wallLength)
                a.warnings.push_back(tr("The smallest openings are %1 wide on a wall %2 long (1/%3 of it): from where the whole wall is seen they read as "
                                        "perforation. Fewer bars (music.events Bar From, Bar To) or a larger Beat Length make them windows.",
                                        whole(least), whole(wallLength), (long long)std::llround(wallLength / least)));
        }
        a.out[3].push_back(Value::integer((long long)ops.size()));
        // The wall: its outline round everything, the openings as holes; Thickness out of the plane (behind it).
        std::unique_ptr<ON_Curve> outline;
        if (notchLeft.empty() && notchRight.empty()) outline = rectOf(pl, -margin, wallLength + margin, 0, contentH + 2 * margin);
        else {
            // Up the right edge and down the left, stepping in round each notch.
            std::sort(notchRight.begin(), notchRight.end(), [](const Notch& p, const Notch& q) { return p.y0 < q.y0; });
            std::sort(notchLeft.begin(), notchLeft.end(), [](const Notch& p, const Notch& q) { return p.y0 > q.y0; });
            ON_Polyline p;
            p.Append(pl.PointAt(0, 0));
            p.Append(pl.PointAt(wallLength, 0));
            for (const Notch& k : notchRight)
                for (const auto& [x, y] : {std::pair{wallLength, k.y0}, std::pair{k.x, k.y0}, std::pair{k.x, k.y1}, std::pair{wallLength, k.y1}}) p.Append(pl.PointAt(x, y));
            p.Append(pl.PointAt(wallLength, contentH));
            p.Append(pl.PointAt(0, contentH));
            for (const Notch& k : notchLeft)
                for (const auto& [x, y] : {std::pair{0.0, k.y1}, std::pair{k.x, k.y1}, std::pair{k.x, k.y0}, std::pair{0.0, k.y0}}) p.Append(pl.PointAt(x, y));
            p.Append(pl.PointAt(0, 0));
            outline = std::make_unique<ON_PolylineCurve>(p);
        }
        std::vector<const ON_Curve*> curves{outline.get()};
        for (const auto& h : holes) curves.push_back(h.get());
        const double tol = tolerance(a.ctx);
        PlanarSurfaces ps = planarSurfaces(curves, pl.zaxis, tol);
        size_t wallAt = ps.breps.size();
        for (size_t i = 0; i < ps.breps.size(); ++i)
            if (ps.outer[i] == 0) wallAt = i;
        if (wallAt == ps.breps.size()) return error = tr("The wall could not be made from its outline and openings."), false;
        if (!ps.crossing.empty()) a.warnings.push_back(tr("%1 openings overlap others and were left out of the wall.", (long long)ps.crossing.size()));
        std::unique_ptr<ON_Brep> wall = std::move(ps.breps[wallAt]);
        if (thick > 0) {
            std::string why;
            auto solid = extrudeSurface(*wall, -thick * pl.zaxis, true, tol, why);
            if (solid) wall = std::move(solid);
            else a.warnings.push_back(why);
        }
        a.out[0].push_back(tagged(std::move(wall), {{"openings", Value::integer((long long)ops.size())}}));
        // Mass and gap: each solid event (each note, with Voids rests) a block in its band.
        for (size_t i = 0; i < n; ++i) {
            const mm::Ev& v = e.ev[i];
            if (rowOf[i] < 0 || v.rest() != !s.restsAreVoid || !(v.duration > kTiny)) continue;
            if (rows == "pitch" && v.rest()) continue;
            const auto [y0, y1] = openingY(rowOf[i]);
            Frame f;
            f.o = pl.origin, f.x = pl.xaxis, f.s = pl.yaxis, f.n = pl.zaxis;
            auto b = boxOf(f, v.start * s.beatLength + 0.5 * s.mullion, (v.start + v.duration) * s.beatLength - 0.5 * s.mullion, y0 + margin,
                           y1 + margin, 0, std::max(thick, 1e-3 * s.beatLength));
            if (b) {
                auto fields = eventFields(v);
                fields.push_back({"row", Value::integer(rowOf[i])});
                a.out[2].push_back(tagged(std::move(b), fields));
            }
        }
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Notes and rests as solid and void: a wall (Beat Length a beat, Margin round it, Thickness behind the plane) with an opening where each rest falls (Voids notes: where each note sounds), one band a voice (or part, or one band), the first at the top; Rows pitch sets each note's opening by its pitch, a band of Pitch Step a semitone. Touching voids merge; Mullion narrows each. Also the solid events as blocks (mass and gap) and the openings' starts and lengths in beats"));
    return k;
}

// ---- Density to Spacing ----------------------------------------------------------------------------------------------------

NodeKind densityKind()
{
    NodeKind k = kind("music.map_density", "Density to Spacing", "Music");
    k.group = "Map";
    k.inputs = {in("Events", Type::Geometry),
                maybe(in("Bars", Type::Geometry)),
                in("Plane", Type::Plane, plane(frontPlane())),
                in("Beat Length", Type::Number, num(1000)),
                in("Window", Type::Number, num(0)),
                in("Min Spacing", Type::Number, num(150)),
                in("Max Spacing", Type::Number, num(900)),
                pick(in("Dense Is", Type::Text, text("close")), {"close", "open"}),
                in("Height", Type::Number, num(3000)),
                in("Member Width", Type::Number, num(0)),
                in("Depth", Type::Number, num(200))};
    k.outputs = {listOut("Members", Type::Geometry), listOut("Windows", Type::Geometry), listOut("Spacing", Type::Number), listOut("Density", Type::Number),
                 out("Count", Type::Integer)};
    k.outputs[1].aside = true;  // 2026-12-23: the windows' outlines lie behind the members; baked by name only
    k.run = [](RunArgs& a, std::string& error) {
        Events e;
        if (!readEvents(a.in[0], e, error)) return false;
        std::vector<mm::BarIn> bars;
        if (!readBars(a.in[1], bars, error)) return false;
        const ON_Plane pl = planeIn(a.in[2], frontPlane());
        mm::DensitySpec s;
        s.beatLength = number(a.in[3]);
        s.window = number(a.in[4]);
        s.minSpacing = number(a.in[5]);
        s.maxSpacing = number(a.in[6]);
        const std::string dense = lowerWord(a.in[7]);
        if (dense != "close" && dense != "open") return error = tr("Dense Is is close or open."), false;
        s.denseIsClose = dense == "close";
        const double h = number(a.in[8]), mw = number(a.in[9]), depth = number(a.in[10]);
        if (!positive(s.beatLength, "Beat Length", error) || !notNegative(s.window, "Window", error) || !positive(s.minSpacing, "Min Spacing", error) ||
            !positive(s.maxSpacing, "Max Spacing", error) || !positive(h, "Height", error) || !notNegative(mw, "Member Width", error) ||
            !positive(depth, "Depth", error))
            return false;
        if (s.maxSpacing < s.minSpacing) return error = tr("Max Spacing is below Min Spacing."), false;
        double end = 0;
        for (const mm::Ev& v : e.ev) end = std::max(end, v.start + v.duration);
        if (end * s.beatLength / s.minSpacing > 200000) return error = tr("That many members (the piece over Min Spacing) are too many."), false;
        const std::vector<mm::Window> ws = mm::densityWindows(e.ev, bars, s);
        Frame f;
        f.o = pl.origin, f.x = pl.xaxis, f.s = pl.yaxis, f.n = pl.zaxis;
        long long count = 0;
        for (size_t w = 0; w < ws.size(); ++w) {
            const mm::Window& win = ws[w];
            a.out[1].push_back(tagged(rectOf(pl, win.start * s.beatLength, (win.start + win.length) * s.beatLength, 0, h),
                                      {{"window", Value::integer((long long)w + 1)}, {"notes", Value::integer(win.notes)},
                                       {"density", Value::number(win.density)}, {"spacing", Value::number(win.spacing)}}));
            a.out[2].push_back(Value::number(win.spacing));
            a.out[3].push_back(Value::number(win.density));
            for (double x : win.members) {
                std::unique_ptr<ON_Geometry> g;
                if (mw > 0) g = boxOf(f, x - mw / 2, x + mw / 2, 0, h, -depth, 0);
                else g = std::make_unique<ON_LineCurve>(ON_Line(pl.PointAt(x, 0), pl.PointAt(x, h)));
                if (!g) continue;
                a.out[0].push_back(tagged(std::move(g), {{"window", Value::integer((long long)w + 1)}, {"spacing", Value::number(win.spacing)}}));
                ++count;
            }
        }
        a.out[4].push_back(Value::integer(count));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Note density as close or open spacing: the notes starting in each bar (or each Window of beats) a beat, mapped from the sparsest to the densest onto Max Spacing to Min Spacing (Dense Is open: the other way), and members laid evenly at that spacing across the bar (Beat Length a beat): lines Height tall, or with Member Width fins Depth deep. For grilles, mullions, louvres"));
    return k;
}

// ---- Pitch to Size -----------------------------------------------------------------------------------------------------------

NodeKind pitchKind()
{
    NodeKind k = kind("music.map_pitch", "Pitch to Size", "Music");
    k.group = "Map";
    k.inputs = {in("Events", Type::Geometry),
                in("Plane", Type::Plane, plane(ON_xy_plane)),
                in("Beat Length", Type::Number, num(1000)),
                pick(in("Direction", Type::Text, text("normal")), {"normal", "across"}),
                in("Low", Type::Integer, integer(-1)),
                in("High", Type::Integer, integer(-1)),
                in("Min Size", Type::Number, num(1000)),
                in("Max Size", Type::Number, num(12000)),
                in("Width", Type::Number, num(800)),
                in("Gap", Type::Number, num(0)),
                pick(in("Chords", Type::Text, text("all")), {"all", "highest", "lowest"})};
    k.outputs = {listOut("Masses", Type::Geometry), listOut("Sizes", Type::Number), listOut("Tops", Type::Point), out("Count", Type::Integer)};
    k.outputs[2].aside = true;  // 2026-12-23: the tops are points on the masses; baked by name only
    k.run = [](RunArgs& a, std::string& error) {
        Events e;
        if (!readEvents(a.in[0], e, error)) return false;
        const ON_Plane pl = planeIn(a.in[1], ON_xy_plane);
        const double bl = number(a.in[2]);
        const std::string dir = lowerWord(a.in[3]), chords = lowerWord(a.in[10]);
        if (dir != "normal" && dir != "across") return error = tr("Direction is normal or across."), false;
        if (chords != "all" && chords != "highest" && chords != "lowest") return error = tr("Chords is all, highest or lowest."), false;
        long long lo = integerOf(a.in[4]), hi = integerOf(a.in[5]);
        const double minS = number(a.in[6]), maxS = number(a.in[7]), width = number(a.in[8]), gap = number(a.in[9]);
        if (!positive(bl, "Beat Length", error) || !positive(minS, "Min Size", error) || !positive(maxS, "Max Size", error) || !positive(width, "Width", error) ||
            !notNegative(gap, "Gap", error))
            return false;
        // Auto range: the score's lowest and highest notes.
        int sLo = 1000, sHi = -1;
        for (const mm::Ev& v : e.ev)
            if (!v.rest()) sLo = std::min(sLo, v.pitch), sHi = std::max(sHi, v.pitch);
        if (lo < 0) lo = sLo;
        if (hi < 0) hi = sHi;
        // Chords: keep only a chord's highest (or lowest) note when asked (notes of a voice starting together).
        std::vector<bool> keep(e.ev.size(), true);
        if (chords != "all") {
            std::map<std::tuple<int, int, long long>, size_t> best;
            for (size_t i = 0; i < e.ev.size(); ++i) {
                const mm::Ev& v = e.ev[i];
                if (v.rest()) continue;
                const auto key = std::make_tuple(v.part, v.voice, (long long)std::llround(v.start * 1e6));
                auto it = best.find(key);
                if (it == best.end()) best[key] = i;
                else if ((chords == "highest") == (v.pitch > e.ev[it->second].pitch)) keep[it->second] = false, it->second = i;
                else keep[i] = false;
            }
        }
        long long count = 0;
        for (size_t i = 0; i < e.ev.size(); ++i) {
            const mm::Ev& v = e.ev[i];
            if (v.rest() || !keep[i]) continue;
            const double size = mm::mapRange(v.pitch, double(lo), double(hi), minS, maxS);
            const Frame f = frameOf(e, i, pl, bl);
            const double x0 = 0.5 * gap, x1 = f.span - 0.5 * gap;
            std::unique_ptr<ON_Brep> b = dir == "normal" ? boxOf(f, x0, x1, -width / 2, width / 2, 0, size) : boxOf(f, x0, x1, 0, size, 0, width);
            if (!b) continue;
            auto fields = eventFields(v);
            fields.push_back({"size", Value::number(size)});
            a.out[0].push_back(tagged(std::move(b), fields));
            a.out[1].push_back(Value::number(size));
            const ON_3dPoint top = dir == "normal" ? f.o + 0.5 * f.span * f.x + size * f.n : f.o + 0.5 * f.span * f.x + size * f.s + 0.5 * width * f.n;
            a.out[2].push_back(Value::point(top));
            ++count;
        }
        a.out[3].push_back(Value::integer(count));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Pitch as height or depth: one mass a note where it sits (placed by Time Layout, or along the plane's x, Beat Length a beat), as long as it sounds less Gap, Width across; its size from Min Size (the Low pitch) to Max Size (the High pitch; -1: the score's lowest and highest), along the plane's normal (up from a plan) or across (up a facade). Chords: every note, or a chord's highest or lowest"));
    return k;
}

// ---- Velocity to Thickness ---------------------------------------------------------------------------------------------------

NodeKind velocityKind()
{
    NodeKind k = kind("music.map_velocity", "Velocity to Thickness", "Music");
    k.group = "Map";
    k.inputs = {in("Events", Type::Geometry),
                in("Plane", Type::Plane, plane(frontPlane())),
                in("Beat Length", Type::Number, num(1000)),
                pick(in("Range", Type::Text, text("score")), {"score", "full"}),
                in("Min Thickness", Type::Number, num(50)),
                in("Max Thickness", Type::Number, num(400)),
                in("Min Overhang", Type::Number, num(200)),
                in("Max Overhang", Type::Number, num(1500)),
                in("Gap", Type::Number, num(0))};
    k.outputs = {listOut("Plates", Type::Geometry), listOut("Thicknesses", Type::Number), listOut("Overhangs", Type::Number), out("Count", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        Events e;
        if (!readEvents(a.in[0], e, error)) return false;
        const ON_Plane pl = planeIn(a.in[1], frontPlane());
        const double bl = number(a.in[2]);
        const std::string range = lowerWord(a.in[3]);
        if (range != "score" && range != "full") return error = tr("Range is score or full."), false;
        const double t0 = number(a.in[4]), t1 = number(a.in[5]), o0 = number(a.in[6]), o1 = number(a.in[7]), gap = number(a.in[8]);
        if (!positive(bl, "Beat Length", error) || !positive(t0, "Min Thickness", error) || !positive(t1, "Max Thickness", error) ||
            !notNegative(o0, "Min Overhang", error) || !notNegative(o1, "Max Overhang", error) || !notNegative(gap, "Gap", error))
            return false;
        double lo = 1, hi = 127;
        if (range == "score") {
            lo = 1e9, hi = -1e9;
            for (const mm::Ev& v : e.ev)
                if (!v.rest()) lo = std::min(lo, double(v.velocity)), hi = std::max(hi, double(v.velocity));
        }
        long long count = 0;
        for (size_t i = 0; i < e.ev.size(); ++i) {
            const mm::Ev& v = e.ev[i];
            if (v.rest()) continue;
            const double t = mm::mapRange(v.velocity, lo, hi, t0, t1), o = mm::mapRange(v.velocity, lo, hi, o0, o1);
            const Frame f = frameOf(e, i, pl, bl);
            // Along the time it sounds, Thickness across (centred on the event), Overhang out along the normal.
            auto b = boxOf(f, 0.5 * gap, f.span - 0.5 * gap, -t / 2, t / 2, 0, std::max(o, 1e-3 * bl));
            if (!b) continue;
            auto fields = eventFields(v);
            fields.push_back({"thickness", Value::number(t)});
            fields.push_back({"overhang", Value::number(o)});
            a.out[0].push_back(tagged(std::move(b), fields));
            a.out[1].push_back(Value::number(t));
            a.out[2].push_back(Value::number(o));
            ++count;
        }
        a.out[3].push_back(Value::integer(count));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Velocity as thickness and overhang: one plate a note where it sits (placed by Time Layout, or along the plane's x), as long as it sounds less Gap, its thickness across and its overhang out along the plane's normal (out of a facade) from the softest to the loudest note (Range score) or over the whole range 1-127 (full)"));
    return k;
}

// ---- Voices to Layers ------------------------------------------------------------------------------------------------------------

NodeKind voiceKind()
{
    NodeKind k = kind("music.map_voice", "Voices to Layers", "Music");
    k.group = "Map";
    k.inputs = {in("Events", Type::Geometry),
                in("Plane", Type::Plane, plane(ON_xy_plane)),
                in("Beat Length", Type::Number, num(1000)),
                pick(in("By", Type::Text, text("voice")), {"voice", "part"}),
                pick(in("Direction", Type::Text, text("across")), {"across", "normal"}),
                in("Spacing", Type::Number, num(2000)),
                pick(in("Order", Type::Text, text("pitch")), {"pitch", "score"})};
    k.outputs = {out("Events", Type::Geometry), listOut("Planes", Type::Plane), out("Layers", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        Events e;
        if (!readEvents(a.in[0], e, error)) return false;
        const ON_Plane pl = planeIn(a.in[1], ON_xy_plane);
        const double bl = number(a.in[2]), spacing = number(a.in[5]);
        const std::string by = lowerWord(a.in[3]), dir = lowerWord(a.in[4]), order = lowerWord(a.in[6]);
        if (by != "voice" && by != "part") return error = tr("By is voice or part."), false;
        if (dir != "across" && dir != "normal") return error = tr("Direction is across or normal."), false;
        if (order != "pitch" && order != "score") return error = tr("Order is pitch or score."), false;
        if (!positive(bl, "Beat Length", error) || !finite(spacing, error)) return false;
        // The layers: each part (and voice); by pitch the highest-sounding first (front, or bottom ... see the description).
        std::map<std::pair<int, int>, std::pair<double, int>> sums;  // key -> pitch sum, notes
        for (const mm::Ev& v : e.ev) {
            auto& s = sums[{v.part, by == "voice" ? v.voice : 0}];
            if (!v.rest()) s.first += v.pitch, ++s.second;
        }
        std::vector<std::pair<int, int>> keys;
        for (const auto& [k2, s] : sums) keys.push_back(k2);
        if (order == "pitch")
            std::stable_sort(keys.begin(), keys.end(), [&](const auto& x, const auto& y) {
                const auto& sx = sums[x];
                const auto& sy = sums[y];
                const double mx = sx.second ? sx.first / sx.second : -1, my = sy.second ? sy.first / sy.second : -1;
                return mx > my;
            });
        std::map<std::pair<int, int>, int> layerOf;
        for (size_t i = 0; i < keys.size(); ++i) layerOf[keys[i]] = int(i);
        const ON_3dVector step = (dir == "across" ? pl.yaxis : pl.zaxis) * spacing;
        const size_t n = e.ev.size();
        std::vector<ON_3dPoint> pts(n);
        auto layer = makeColumn("layer", Domain::Point, AType::Integer, n);
        auto tangent = makeColumn("tangent", Domain::Point, AType::Vector, n);
        auto span = makeColumn("span", Domain::Point, AType::Number, n);
        for (size_t i = 0; i < n; ++i) {
            const mm::Ev& v = e.ev[i];
            const int L = layerOf[{v.part, by == "voice" ? v.voice : 0}];
            const Frame f = frameOf(e, i, pl, bl);
            pts[i] = f.o + double(L) * step;
            layer->ints[i] = L;
            tangent->vec[i] = f.x;
            span->num[i] = f.span;
        }
        a.out[0].push_back(placedCloud(e, pts, {layer, tangent, span}));
        for (size_t L = 0; L < keys.size(); ++L) {
            ON_Plane p = pl;
            p.Translate(double(L) * step);
            a.out[1].push_back(Value::plane(p));
        }
        a.out[2].push_back(Value::integer((long long)keys.size()));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Voices as layers: each voice (or part) moved onto a layer of its own, Spacing apart, across the plane (front to back in a plan) or along its normal (one above the other), the highest-sounding first (Order pitch) or in the score's order. The events stay placed (tangent, span, the new layer), so Pitch to Size and Velocity to Thickness build each layer where it is; also each layer's plane"));
    return k;
}

// ---- Motif Transforms ----------------------------------------------------------------------------------------------------------

// Occurrences as text (lines, JSON) or as a point cloud carrying start, length and relation (64B's motif table).
bool readOccurrences(const Data& d, std::vector<mm::Occurrence>& out, std::string& error)
{
    out.clear();
    std::string text;
    for (const Value& v : d) {
        if (const std::string* t = v.asText()) {
            text += *t + "\n";
            continue;
        }
        const auto* g = v.asGeometry();
        const AttrPtr have = g && *g ? attributesOf(*g) : nullptr;
        const Column* cStart = have ? have->find("start") : nullptr;
        const Column* cLen = have ? (have->find("length") ? have->find("length") : have->find("duration")) : nullptr;
        const Column* cRel = have ? have->find("relation") : nullptr;
        if (!cStart || !cLen) {
            if (v.empty()) continue;
            return error = tr("Occurrences takes text (start length relation, one a line, or JSON) or points carrying start, length and relation."), false;
        }
        const Column* cFac = have->find("factor");
        const Column* cTr = have->find("transpose");
        const Column* cMotif = have->find("motif");  // card 64D: 64B's Marks say which motif
        for (size_t i = 0; i < cStart->size(); ++i) {
            mm::Occurrence o;
            o.start = cStart->numberAt(i);
            o.length = cLen->numberAt(i);
            if (cRel && cRel->type == AType::Text && i < cRel->txt.size()) o.relation = cRel->txt[i];
            if (cFac) o.factor = cFac->numberAt(i);
            if (cTr) o.transpose = cTr->numberAt(i);
            if (cMotif) o.motif = cMotif->type == AType::Text ? (i < cMotif->txt.size() ? cMotif->txt[i] : std::string()) : std::to_string((long long)std::llround(cMotif->numberAt(i)));
            mm::MotifOps ops;
            if (!mm::relationOps(o.relation, ops, error)) return false;
            out.push_back(o);
        }
    }
    if (!text.empty()) {
        std::vector<mm::Occurrence> more;
        if (!mm::parseOccurrences(text, more, error)) return false;
        out.insert(out.end(), more.begin(), more.end());
    }
    if (out.empty()) return error = tr("Give the motif's occurrences: start length relation, one a line (0 4 identity; 4 4 inversion)."), false;
    return true;
}

NodeKind motifKind()
{
    NodeKind k = kind("music.map_motif", "Motif Transforms", "Music");
    k.group = "Map";
    k.inputs = {whole("Shape", Type::Geometry),
                multiline(whole("Occurrences", Type::Any, text("0 4 identity\n4 4 inversion\n8 4 retrograde\n12 8 augmentation"))),
                in("Plane", Type::Plane, plane(ON_xy_plane)),
                in("Beat Length", Type::Number, num(1000)),
                in("Pitch Step", Type::Number, num(100)),
                in("Base Length", Type::Number, num(0)),
                in("Factor", Type::Number, num(2)),
                in("Motif", Type::Integer, integer(0))};  // card 64D: one of 64B's motifs (0: every occurrence given)
    k.outputs = {listOut("Shapes", Type::Geometry), listOut("Relations", Type::Text), listOut("Factor", Type::Number), out("Count", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<GeomPtr> shapes;
        for (const Value& v : a.in[0])
            if (const auto* g = v.asGeometry(); g && *g) shapes.push_back(*g);
        if (shapes.empty()) return error = tr("Give a base Shape (curves, surfaces or solids) for the motif."), false;
        std::vector<mm::Occurrence> occ;
        if (!readOccurrences(a.in[1], occ, error)) return false;
        if (const long long only = a.in.size() > 7 && !a.in[7].empty() ? integerOf(a.in[7]) : 0; only > 0) {
            // 64B numbers its motifs 1, 2 ... (text may write M1); keep that one's occurrences.
            const std::string want = std::to_string(only);
            std::vector<mm::Occurrence> kept;
            std::vector<std::string> seen;
            for (const mm::Occurrence& o : occ) {
                std::string m = o.motif;
                if (!m.empty() && (m[0] == 'M' || m[0] == 'm')) m.erase(0, 1);
                if (m == want) kept.push_back(o);
                if (!o.motif.empty() && std::find(seen.begin(), seen.end(), o.motif) == seen.end()) seen.push_back(o.motif);
            }
            if (kept.empty()) {
                std::string list;
                for (const auto& sname : seen) list += (list.empty() ? "" : ", ") + sname;
                return error = tr("Motif %1: no occurrence of that motif (%2).", only, list.empty() ? tr("the occurrences name no motif") : tr("motifs %1", list)), false;
            }
            occ = std::move(kept);
        }
        const ON_Plane pl = planeIn(a.in[2], ON_xy_plane);
        mm::MotifSpec s;
        s.beatLength = number(a.in[3]);
        s.pitchStep = number(a.in[4]);
        s.baseLength = number(a.in[5]);
        s.factor = number(a.in[6]);
        if (!positive(s.beatLength, "Beat Length", error) || !finite(s.pitchStep, error) || !notNegative(s.baseLength, "Base Length", error) ||
            !positive(s.factor, "Factor", error))
            return false;
        if (occ.size() * shapes.size() > 20000) return error = tr("%1 copies are too many.", (long long)(occ.size() * shapes.size())), false;
        // The base's box in the plane.
        ON_Xform toPlane;
        toPlane.ChangeBasis(ON_Plane::World_xy, pl);
        ON_BoundingBox box;
        for (const GeomPtr& g : shapes) g->GetTightBoundingBox(box, true, &toPlane);
        if (!box.IsValid()) return error = tr("Give a base Shape (curves, surfaces or solids) for the motif."), false;
        // What the base stands for: Base Length, else the first identity occurrence's length.
        double ref = s.baseLength;
        if (!(ref > 0))
            for (const mm::Occurrence& o : occ) {
                mm::MotifOps ops;
                mm::relationOps(o.relation, ops, error);
                if (!ops.scaled && o.length > 0) {
                    ref = o.length;
                    break;
                }
            }
        error.clear();
        for (size_t i = 0; i < occ.size(); ++i) {
            const mm::Occurrence& o = occ[i];
            mm::MotifOps ops;
            if (!mm::relationOps(o.relation, ops, error)) return false;
            double scale = 1;
            const ON_Xform x = mm::motifTransform(o, ops, pl, box.m_min.x, box.m_max.x, box.m_min.y, box.m_max.y, s, ref, scale);
            for (const GeomPtr& g : shapes) {
                Value moved;
                std::string why;
                if (!transformValue(Value::geometry(bareGeometry(g)), x, moved, why)) return error = why, false;
                const auto* mg = moved.asGeometry();
                if (!mg || !*mg) continue;
                std::unique_ptr<ON_Geometry> copy((*mg)->Duplicate());
                a.out[0].push_back(tagged(std::move(copy), {{"occurrence", Value::integer((long long)i + 1)}, {"relation", Value::text(o.relation)},
                                                            {"start", Value::number(o.start)}, {"length", Value::number(o.length)},
                                                            {"factor", Value::number(scale)}, {"transpose", Value::number(o.transpose)}}));
            }
            a.out[1].push_back(Value::text(o.relation));
            a.out[2].push_back(Value::number(scale));
        }
        a.out[3].push_back(Value::integer((long long)occ.size()));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Motif variations as transforms of a base Shape: one copy an occurrence (start length relation, one a line, JSON [{\"start\": 0, \"length\": 5, \"relation\": \"inversion\"}], or Motifs' (music.motifs) Marks linked as they are, Motif picking one motif), its left edge at start × Beat Length along the plane's x; inversion mirrors it upside down, retrograde back to front, retrograde-inversion both, augmentation scales it up (by the occurrence's factor, else its length over the base's, else Factor), diminution down, transposition raises it Pitch Step a semitone. For tracery, patterns and jewellery"));
    return k;
}

// ---- Form to Sequence ----------------------------------------------------------------------------------------------------------

bool readSections(const Data& d, std::vector<mm::Section>& out, std::string& error)
{
    out.clear();
    std::string text;
    for (const Value& v : d) {
        if (const std::string* t = v.asText()) {
            text += *t + "\n";
            continue;
        }
        const auto* g = v.asGeometry();
        const AttrPtr have = g && *g ? attributesOf(*g) : nullptr;
        const Column* cStart = have ? have->find("start") : nullptr;
        const Column* cLen = have ? (have->find("length") ? have->find("length") : have->find("duration")) : nullptr;
        const Column* cEnd = have && !cLen ? have->find("end") : nullptr;  // card 64D: 64B's Form gives start and end
        if (!cStart || (!cLen && !cEnd)) {
            if (v.empty()) continue;
            return error = tr("Sections takes text (label start length [role], one a line, or JSON) or points carrying label, start and length."), false;
        }
        const Column* cLabel = have->find("label");
        const Column* cRole = have->find("role");
        const Column* cInt = have->find("intensity");
        for (size_t i = 0; i < cStart->size(); ++i) {
            mm::Section s;
            s.start = cStart->numberAt(i);
            s.length = cLen ? cLen->numberAt(i) : cEnd->numberAt(i) - s.start;
            if (cLabel && cLabel->type == AType::Text && i < cLabel->txt.size()) s.label = cLabel->txt[i];
            if (cRole && cRole->type == AType::Text && i < cRole->txt.size()) s.role = cRole->txt[i];
            if (cInt) s.intensity = cInt->numberAt(i);
            out.push_back(s);
        }
    }
    if (!text.empty()) {
        std::vector<mm::Section> more;
        if (!mm::parseSections(text, more, error)) return false;
        out.insert(out.end(), more.begin(), more.end());
    }
    if (out.empty()) return error = tr("Give the form's sections: label start length [role], one a line."), false;
    for (const mm::Section& s : out)
        if (!s.role.empty() && !mm::isRole(s.role)) return error = tr("Sections: \"%1\" is not a role (entrance, development, climax, return).", s.role), false;
    std::stable_sort(out.begin(), out.end(), [](const mm::Section& a, const mm::Section& b) { return a.start < b.start; });
    return true;
}

NodeKind formKind()
{
    NodeKind k = kind("music.map_form", "Form to Sequence", "Music");
    k.group = "Map";
    k.inputs = {multiline(whole("Sections", Type::Any, text("A 0 16\nB 16 16\nC 32 16\nA' 48 8"))),
                maybe(in("Events", Type::Geometry)),
                in("Plane", Type::Plane, plane(ON_xy_plane)),
                maybe(in("Path", Type::Geometry)),
                in("Beat Length", Type::Number, num(1000)),
                in("Width", Type::Number, num(6000)),
                in("Height", Type::Number, num(4000)),
                in("Gap", Type::Number, num(1000)),
                multiline(in("Shape", Type::Text, text("entrance 0.6 0.6\ndevelopment 1 1\nclimax 1.4 2\nreturn 0.8 0.7"))),
                pick(in("Size By", Type::Text, text("auto")), {"auto", "intensity", "role"})};
    k.outputs = {listOut("Zones", Type::Geometry), listOut("Masses", Type::Geometry), listOut("Roles", Type::Text), listOut("Labels", Type::Text),
                 out("Path", Type::Geometry), out("Count", Type::Integer), listOut("Intensity", Type::Number), out("Report", Type::Text)};
    // 2026-12-23: the masses are the result; the zones are their footprints and the path their centre line: set aside
    // (given downstream, baked by name: out=Zones).
    k.outputs[0].aside = k.outputs[4].aside = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<mm::Section> secs;
        if (!readSections(a.in[0], secs, error)) return false;
        if (secs.size() > 10000) return error = tr("%1 sections are too many.", (long long)secs.size()), false;
        // 2026-12-23: the intensities not given, from the events (notes a beat, loudness, register, texture: the measures
        // that differ between the sections).
        if (!a.in[1].empty() && !a.in[1][0].empty()) {
            Events e;
            if (!readEvents(a.in[1], e, error)) return false;
            mm::fillIntensities(e.ev, secs);
        }
        std::string climax;
        mm::assignRoles(secs, &climax);
        // 2026-12-23: what sizes a zone. By intensity (when every section's is known) sections of the same music come out
        // the same size and the most intense the largest, between the smallest and the largest factors Shape holds; by
        // role each takes its role's factors, as before.
        const std::string sizeBy = a.in.size() > 9 && !a.in[9].empty() ? lowerWord(a.in[9]) : std::string("auto");
        if (sizeBy != "auto" && sizeBy != "intensity" && sizeBy != "role") return error = tr("Size By is auto, intensity or role."), false;
        std::vector<double> scale = sizeBy == "role" ? std::vector<double>() : mm::intensityScale(secs);
        if (sizeBy == "intensity" && scale.empty())
            return error = tr("Size By intensity needs each section's intensity: link Events, or write intensity=0.8 on each section."), false;
        const ON_Plane pl = planeIn(a.in[2], ON_xy_plane);
        const ON_Curve* path = a.in[3].empty() ? nullptr : curveOf(a.in[3]);
        if (!a.in[3].empty() && !a.in[3][0].empty() && !path) return error = tr("Path: give a curve for the sequence to follow."), false;
        const double bl = number(a.in[4]), w = number(a.in[5]), h = number(a.in[6]), gap = number(a.in[7]);
        if (!positive(bl, "Beat Length", error) || !positive(w, "Width", error) || !positive(h, "Height", error) || !notNegative(gap, "Gap", error)) return false;
        // Each role's width and height factors.
        std::map<std::string, std::pair<double, double>> shape = {{"entrance", {0.6, 0.6}}, {"development", {1, 1}}, {"climax", {1.4, 2}}, {"return", {0.8, 0.7}}};
        {
            std::string t = words(a.in[8]);
            for (char& c : t)
                if (c == ';' || c == ',') c = '\n';
            std::istringstream lines(t);
            for (std::string line; std::getline(lines, line);) {
                std::istringstream ws(line);
                std::string role;
                double fw = 0, fh = 0;
                if (!(ws >> role)) continue;
                for (char& c : role) c = char(std::tolower(static_cast<unsigned char>(c)));
                if (!mm::isRole(role) || !(ws >> fw >> fh) || !(fw > 0) || !(fh > 0))
                    return error = tr("Shape: one role a line with its width and height factors (climax 1.4 2)."), false;
                shape[role] = {fw, fh};
            }
        }
        double pathLen = 0;
        ArcLengthTable table;
        if (path) {
            pathLen = arcLength(*path, path->Domain().Min(), path->Domain().Max());
            if (!(pathLen > kTiny)) return error = tr("Path: give a curve for the sequence to follow."), false;
            table = arcLengthTable(*path);
        }
        double total = 0;
        for (const mm::Section& s : secs) total += s.length * bl;
        total += gap * double(secs.size() - 1);
        const double fit = path && total > pathLen ? pathLen / total : 1.0;  // a path shorter than the sequence: squeezed onto it
        if (fit < 1) a.warnings.push_back(tr("The sequence is longer than the Path; it was fitted to the path's length."));
        auto at = [&](double along, ON_3dPoint& p, ON_3dVector& x) {
            if (!path) {
                p = pl.PointAt(along, 0);
                x = pl.xaxis;
                return;
            }
            const double t = parametersAtLengths(*path, table, {std::clamp(along, 0.0, pathLen)}).front();
            p = path->PointAt(t);
            x = path->TangentAt(t);
        };
        ON_Polyline centres;
        double along = 0;
        double fwLo = 1e300, fwHi = 0, fhLo = 1e300, fhHi = 0;
        for (const auto& [role, factors] : shape)
            fwLo = std::min(fwLo, factors.first), fwHi = std::max(fwHi, factors.first), fhLo = std::min(fhLo, factors.second), fhHi = std::max(fhHi, factors.second);
        for (size_t i = 0; i < secs.size(); ++i) {
            const mm::Section& s = secs[i];
            auto [fw, fh] = shape[s.role];
            if (!scale.empty()) fw = fwLo + scale[i] * (fwHi - fwLo), fh = fhLo + scale[i] * (fhHi - fhLo);
            const double len = s.length * bl * fit, width = w * fw, height = h * fh;
            ON_3dPoint p0, p1;
            ON_3dVector x0, x1;
            at(along, p0, x0);
            at(along + len, p1, x1);
            ON_3dVector x = p1 - p0;
            x = x - (x * pl.zaxis) * pl.zaxis;
            if (!x.Unitize()) x = pl.xaxis;
            ON_3dVector side = ON_CrossProduct(pl.zaxis, x);
            side.Unitize();
            const double chord = (p1 - p0).Length();
            Frame f;
            f.o = p0, f.x = x, f.s = side, f.n = pl.zaxis;
            ON_Polyline r;
            r.Append(p0 - side * (width / 2));
            r.Append(p0 + x * chord - side * (width / 2));
            r.Append(p0 + x * chord + side * (width / 2));
            r.Append(p0 + side * (width / 2));
            r.Append(r[0]);
            const std::vector<std::pair<std::string, Value>> fields = {
                {"index", Value::integer((long long)i + 1)}, {"label", Value::text(s.label)},      {"role", Value::text(s.role)},
                {"start", Value::number(s.start)},           {"length", Value::number(s.length)}, {"intensity", Value::number(s.intensity)}};
            // 2026-12-23: a baked zone or mass is named by its section and role ("A entrance"), so the form reads in the model.
            model::Attrs named;
            named.name = s.label.empty() ? s.role : s.label + " " + s.role;
            auto zone = std::make_unique<ON_PolylineCurve>(r);
            model::putAttrs(*zone, named);
            a.out[0].push_back(tagged(std::move(zone), fields));
            if (auto b = boxOf(f, 0, chord, -width / 2, width / 2, 0, height)) {
                model::putAttrs(*b, named);
                a.out[1].push_back(tagged(std::move(b), fields));
            }
            a.out[2].push_back(Value::text(s.role));
            a.out[3].push_back(Value::text(s.label));
            centres.Append(p0 + x * (chord / 2));
            along += len + gap * fit;
        }
        if (centres.Count() >= 2) a.out[4].push_back(geometry(std::make_unique<ON_PolylineCurve>(centres)));
        a.out[5].push_back(Value::integer((long long)secs.size()));
        for (const mm::Section& s : secs) a.out[6].push_back(Value::number(s.intensity));
        a.out[7].push_back(Value::text((scale.empty() ? std::string("sized by role") : std::string("sized by intensity")) + "; " + climax));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Form as a spatial sequence: one zone a section (label start length [role], one a line, JSON, or Form's (music.form) Sections linked as they are), in order along the plane's x or a Path, Beat Length a beat, Gap between. Size By auto: when each section's intensity is known (Form's Sections carry it, or Events are linked: notes a beat, loudness, register and texture, whichever differ) a zone's width and height follow it between the smallest and largest factors in Shape, so the same music comes back the same size and the most intense section is the largest; otherwise, or with Size By role, each takes its role's factors from Shape. Roles: the first the entrance, the last the return, the most intense section after the first the climax when it stands a tenth above the first (else no climax; without intensities the longest middle section), the rest development. Zones are plan outlines, Masses boxes to give Building Rules; Intensity and Report say what was decided"));
    return k;
}

// ---- Intervals to Ratios --------------------------------------------------------------------------------------------------------

std::string ratioName(int p, int q) { return std::to_string(p) + ":" + std::to_string(q); }

NodeKind ratioKind()
{
    NodeKind k = kind("music.map_ratio", "Intervals to Ratios", "Music");
    k.group = "Map";
    k.inputs = {in("Events", Type::Geometry),
                pick(in("Intervals", Type::Text, text("melodic")), {"melodic", "harmonic", "both"}),
                pick(in("Compound", Type::Text, text("reduce")), {"reduce", "keep"}),
                in("Plane", Type::Plane, plane(frontPlane())),
                in("Unit", Type::Number, num(1000)),
                in("Top", Type::Integer, integer(3))};
    k.outputs = {listOut("Ratios", Type::Text), listOut("Values", Type::Number), listOut("Counts", Type::Integer), out("Systems", Type::Text),
                 listOut("Rectangles", Type::Geometry), listOut("Widths", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        Events e;
        if (!readEvents(a.in[0], e, error)) return false;
        mm::IntervalKind kindI;
        if (!mm::intervalKindFromWord(words(a.in[1]), kindI)) return error = tr("Intervals is melodic, harmonic or both."), false;
        const std::string comp = lowerWord(a.in[2]);
        if (comp != "reduce" && comp != "keep") return error = tr("Compound is reduce or keep."), false;
        const ON_Plane pl = planeIn(a.in[3], frontPlane());
        const double unit = number(a.in[4]);
        const long long top = integerOf(a.in[5]);
        if (!positive(unit, "Unit", error)) return false;
        if (top < 0 || top > 1000) return error = tr("Top is 0 to 1000."), false;
        std::vector<mm::IntervalCount> seq;
        const auto counts = mm::intervalCounts(e.ev, kindI, comp == "reduce", &seq);
        if (counts.empty()) a.warnings.push_back(tr("No intervals: the events need two notes in a voice (melodic) or a chord (harmonic)."));
        std::string systems;
        double x = 0;
        for (size_t i = 0; i < counts.size(); ++i) {
            const mm::IntervalCount& c = counts[i];
            a.out[0].push_back(Value::text(ratioName(c.p, c.q)));
            a.out[1].push_back(Value::number(double(c.p) / c.q));
            a.out[2].push_back(Value::integer(c.count));
            // The proportion systems write a whole-number ratio small to large (a fifth 2:3).
            const std::string whole = ratioName(c.q, c.p);
            if (whole == "1:1" || whole == "1:2" || whole == "2:3" || whole == "3:4" || whole == "3:5")
                systems += (systems.empty() ? "" : ", ") + whole;
            if ((long long)i < top) {
                const double wdt = unit * double(c.p) / c.q, hgt = unit;  // long side the ratio of the short
                a.out[4].push_back(tagged(rectOf(pl, x, x + wdt, 0, hgt), {{"ratio", Value::text(ratioName(c.p, c.q))},
                                                                         {"value", Value::number(double(c.p) / c.q)},
                                                                         {"semitones", Value::integer(c.semitones)},
                                                                         {"count", Value::integer(c.count)}}));
                x += wdt + 0.25 * unit;
            }
        }
        a.out[3].push_back(Value::text(systems.empty() ? "whole" : systems));
        for (const mm::IntervalCount& c : seq) a.out[5].push_back(Value::number(unit * double(c.p) / c.q));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Interval ratios as dimension ratios: the events' intervals (melodic: note to note in each voice; harmonic: within each chord) as just intonation's small whole-number ratios (octave 2:1, fifth 3:2, fourth 4:3, major third 5:4 ...), the most frequent first with their counts; Systems names the ones the proportion systems know (2:3, 3:4 ...) for Proportion Analysis and Control Lines; the Top ones as rectangles Unit high; Widths a Unit times each melodic interval's ratio, in order, for a bay rhythm"));
    return k;
}

[[maybe_unused]] const bool kMusicMapKindsAdded = addKindSource([] {
    return std::vector<NodeKind>{timeKind(), baysKind(), solidVoidKind(), densityKind(), pitchKind(), velocityKind(), voiceKind(), motifKind(), formKind(), ratioKind()};
});

}  // namespace

}  // namespace dn::nodes::kindlib
