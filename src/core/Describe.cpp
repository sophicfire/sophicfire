// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Describe.h"

#include "core/Blocks.h"

#include <cmath>
#include <cstdio>

#include "core/Check.h"
#include "core/Command.h"
#include "core/CurveMath.h"
#include "core/Document.h"

namespace dn {

namespace {

constexpr int kMaxFaces = 50;

std::string num(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.6g", std::fabs(v) < 1e-12 ? 0.0 : v);
    return buf;
}

std::string point(const ON_3dPoint& p) { return "(" + num(p.x) + ", " + num(p.y) + ", " + num(p.z) + ")"; }

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return s.Array() ? std::string(s.Array()) : std::string();
}

double lengthOf(const ON_Curve& c) { return arcLength(c, c.Domain()[0], c.Domain()[1]); }

// Uniform: the interior knots evenly spaced (end knots aside); repeated: interior knots of multiplicity > 1.
std::string knotWords(const ON_NurbsCurve& n)
{
    const int order = n.Order(), cvs = n.CVCount();
    const double* k = n.Knot();
    const int count = n.KnotCount();
    int repeated = 0;
    for (int i = order - 1; i < cvs;) {
        int m = 1;
        while (i + m < cvs && k[i + m] == k[i]) ++m;
        if (i > order - 1 && m > 1) ++repeated;
        i += m;
    }
    bool uniform = true;
    const double step = k[order - 1 + 1] - k[order - 1];
    for (int i = order - 1; i < cvs; ++i)
        if (std::fabs((k[i + 1] - k[i]) - step) > 1e-9 * std::max(1.0, std::fabs(step))) uniform = false;
    (void)count;
    std::string w = uniform ? "uniform knots" : "non-uniform knots";
    if (repeated) w += ", " + std::to_string(repeated) + (repeated == 1 ? " repeated interior knot" : " repeated interior knots");
    return w;
}

std::string closedWords(const ON_Curve& c)
{
    if (c.IsPeriodic()) return "closed (periodic)";
    return c.IsClosed() ? "closed" : "open";
}

// One line for a curve (no line break).
std::string curveLine(const Document& doc, const ON_Curve& c)
{
    const double tol = doc.absoluteTolerance();
    if (const auto* l = ON_LineCurve::Cast(&c)) return "line, length " + lengthText(doc, l->m_line.Length(), 3);
    if (const auto* a = ON_ArcCurve::Cast(&c)) {
        if (a->IsCircle()) return "circle, radius " + lengthText(doc, a->Radius(), 3) + ", centre " + point(a->m_arc.Center());
        return "arc, radius " + lengthText(doc, a->Radius(), 3) + ", angle " + num(a->m_arc.AngleDegrees()) + "°, length " +
               lengthText(doc, a->m_arc.Length(), 3);
    }
    if (const auto* p = ON_PolylineCurve::Cast(&c))
        return "polyline, " + std::to_string(p->PointCount()) + " points, length " + lengthText(doc, lengthOf(c), 3) + ", " + closedWords(c);
    if (const auto* pc = ON_PolyCurve::Cast(&c))
        return "polycurve, " + std::to_string(pc->Count()) + " segments, length " + lengthText(doc, lengthOf(c), 3) + ", " + closedWords(c);
    if (const auto* n = ON_NurbsCurve::Cast(&c)) {
        std::string w = "NURBS curve, degree " + std::to_string(n->Degree()) + ", " + std::to_string(n->CVCount()) + " control points, " +
                        knotWords(*n) + (n->IsRational() ? ", rational" : ", non-rational") + ", length " +
                        lengthText(doc, lengthOf(c), 3) + ", " + closedWords(c);
        ON_Arc arc;
        if (n->IsLinear(tol)) w += " (like a line)";
        else if (n->IsArc(nullptr, &arc, tol)) w += std::string(" (like ") + (arc.IsCircle() ? "a circle" : "an arc") + ", radius " + lengthText(doc, arc.Radius(), 3) + ")";
        return w;
    }
    return std::string(c.ClassId()->ClassName()) + ", length " + lengthText(doc, lengthOf(c), 3);
}

std::string curveText(const Document& doc, const ON_Curve& c)
{
    std::string t = "  " + curveLine(doc, c) + "\n";
    if (const auto* pc = ON_PolyCurve::Cast(&c))
        for (int i = 0; i < pc->Count(); ++i)
            if (const ON_Curve* s = pc->SegmentCurve(i)) t += "    Segment " + std::to_string(i + 1) + ": " + curveLine(doc, *s) + "\n";
    if (c.IsClosed()) t += "  Starts and ends at " + point(c.PointAtStart()) + "\n";
    else t += "  From " + point(c.PointAtStart()) + " to " + point(c.PointAtEnd()) + "\n";
    return t;
}

std::string shapeOf(const Document& doc, const ON_Surface& s)
{
    const double tol = doc.absoluteTolerance();
    ON_Cylinder cyl;
    ON_Sphere sph;
    ON_Cone cone;
    ON_Torus tor;
    if (s.IsPlanar(nullptr, tol)) return "a plane";
    if (s.IsSphere(&sph, tol)) return "a sphere, radius " + lengthText(doc, sph.Radius(), 3);
    if (s.IsCylinder(&cyl, tol)) return "a cylinder, radius " + lengthText(doc, cyl.circle.Radius(), 3);
    if (s.IsCone(&cone, tol)) return "a cone";
    if (s.IsTorus(&tor, tol)) return "a torus, radii " + lengthText(doc, tor.major_radius, 3) + " and " + lengthText(doc, tor.minor_radius, 3);
    return {};
}

std::string surfaceLine(const Document& doc, const ON_Surface& s)
{
    std::string w;
    if (ON_PlaneSurface::Cast(&s)) return "plane";
    if (ON_RevSurface::Cast(&s)) w = "surface of revolution";
    else if (ON_SumSurface::Cast(&s)) w = "extrusion";
    else if (const auto* n = ON_NurbsSurface::Cast(&s)) {
        w = "NURBS, degree " + std::to_string(n->Degree(0)) + " × " + std::to_string(n->Degree(1)) + ", " + std::to_string(n->CVCount(0)) +
            " × " + std::to_string(n->CVCount(1)) + " control points";
        if (n->IsRational()) w += ", rational";
    } else {
        w = s.ClassId()->ClassName();
    }
    const std::string like = shapeOf(doc, s);
    if (!like.empty()) w += " (like " + like + ")";
    return w;
}

bool untrimmed(const ON_BrepFace& f)
{
    if (f.LoopCount() != 1) return false;
    const ON_BrepLoop* l = f.OuterLoop();
    if (!l) return false;
    for (int i = 0; i < l->TrimCount(); ++i) {
        const ON_BrepTrim* t = l->Trim(i);
        if (!t) return false;
        const auto iso = t->m_iso;
        if (iso != ON_Surface::W_iso && iso != ON_Surface::S_iso && iso != ON_Surface::E_iso && iso != ON_Surface::N_iso) return false;
    }
    return true;
}

std::string faceLine(const Document& doc, const ON_BrepFace& f)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return "no surface";
    std::string w = surfaceLine(doc, *s);
    double width = 0, height = 0;
    if (s->GetSurfaceSize(&width, &height)) w += ", " + (s->IsPlanar(nullptr, doc.absoluteTolerance()) ? std::string() : std::string("about ")) + num(width) + " × " + num(height);
    w += untrimmed(f) ? ", untrimmed" : (f.LoopCount() > 1 ? ", trimmed, " + std::to_string(f.LoopCount() - 1) + (f.LoopCount() == 2 ? " hole" : " holes") : ", trimmed");
    if (s->IsClosed(0) || s->IsClosed(1))
        w += std::string(", closed in ") + (s->IsClosed(0) && s->IsClosed(1) ? "u and v" : s->IsClosed(0) ? "u" : "v");
    return w;
}

std::string brepText(const Document& doc, const ON_Brep& b)
{
    std::string t = "  " + std::to_string(b.m_F.Count()) + (b.m_F.Count() == 1 ? " face, " : " faces, ") + std::to_string(b.m_E.Count()) +
                    " edges, " + std::to_string(b.m_V.Count()) + " vertices\n";
    const int n = b.m_F.Count();
    for (int i = 0; i < n && i < kMaxFaces; ++i) t += "  Face " + std::to_string(i + 1) + ": " + faceLine(doc, b.m_F[i]) + "\n";
    if (n > kMaxFaces) t += "  ... and " + std::to_string(n - kMaxFaces) + " more faces\n";
    return t;
}

std::string kindOf(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) {
        if (b->m_F.Count() == 1) return b->IsSolid() ? "Surface (closed)" : (untrimmed(b->m_F[0]) ? "Surface (untrimmed)" : "Surface (trimmed)");
        return b->IsSolid() ? "Polysurface (closed solid)" : "Polysurface (open)";
    }
    if (const auto* c = ON_Curve::Cast(&g)) return c->IsClosed() ? "Closed curve" : "Curve";
    if (ON_Mesh::Cast(&g)) return "Mesh";
    if (const auto* s = ON_SubD::Cast(&g)) return s->IsSolid() ? "SubD (closed)" : "SubD";
    if (ON_Point::Cast(&g)) return "Point";
    if (ON_PointCloud::Cast(&g)) return "Point cloud";
    if (ON_TextDot::Cast(&g)) return "Dot";
    if (ON_Hatch::Cast(&g)) return "Hatch";
    if (ON_Text::Cast(&g)) return "Text";
    if (ON_Leader::Cast(&g)) return "Leader";
    if (ON_Dimension::Cast(&g)) return "Dimension";
    if (ON_InstanceRef::Cast(&g)) return "Block instance";
    return g.ClassId()->ClassName();
}

}  // namespace

std::string describeObject(const Document& doc, const Object& o)
{
    const ON_Geometry& g = *o.geometry;
    std::string t = kindOf(g);
    if (o.layer >= 0 && o.layer < int(doc.layers().size())) t += ", layer \"" + doc.layers()[size_t(o.layer)].name + "\"";
    if (!o.name.empty()) t += ", name \"" + o.name + "\"";
    t += "\n";
    if (ON_UuidIsNotNil(o.uuid)) {
        char id[48];
        ON_UuidToString(o.uuid, id);
        t += std::string("  ID ") + id + "\n";
    }
    if (const auto* ref = ON_InstanceRef::Cast(&g)) {
        const BlockDefinition* b = doc.block(ref->m_instance_definition_uuid);
        t += "  Instance of block \"" + (b ? b->name : std::string("?")) + "\"" + (isMirrored(ref->m_xform) ? ", mirrored" : "") + "\n";
    }
    // Valid or not, in Check's words (the rest of its sentence repeats what follows).
    const CheckResult r = checkGeometry(g, doc.absoluteTolerance());
    if (r.valid) t += "  Valid.\n";
    else {
        t += "  " + r.summary + "\n";
        for (const auto& d : r.details) t += "    " + d + "\n";
    }
    if (const auto* b = ON_Brep::Cast(&g)) t += brepText(doc, *b);
    else if (const auto* c = ON_Curve::Cast(&g)) t += curveText(doc, *c);
    else if (const auto* m = ON_Mesh::Cast(&g)) {
        const int quads = m->QuadCount(), tris = m->TriangleCount();
        t += "  " + std::to_string(m->VertexCount()) + " vertices, " + std::to_string(m->FaceCount()) + " faces (" + std::to_string(tris) +
             " triangles, " + std::to_string(quads) + " quads), " + (m->HasVertexNormals() ? "with normals" : "no normals") + ", " +
             (m->IsClosed() ? "closed" : "open") + "\n";
    } else if (const auto* s = ON_SubD::Cast(&g)) {
        t += "  " + std::to_string(s->VertexCount()) + " control points, " + std::to_string(s->EdgeCount()) + " edges, " +
             std::to_string(s->FaceCount()) + " faces, " + (s->IsSolid() ? "closed" : "open") + "\n";
    } else if (const auto* p = ON_Point::Cast(&g)) {
        t += "  At " + point(p->point) + "\n";
    } else if (const auto* c = ON_PointCloud::Cast(&g)) {
        t += "  " + std::to_string(c->m_P.Count()) + (c->m_P.Count() == 1 ? " point" : " points") + (c->HasPointColors() ? ", with colours" : "") + "\n";
    } else if (const auto* d = ON_TextDot::Cast(&g)) {
        t += "  \"" + utf8(ON_wString(d->PrimaryText())) + "\" at " + point(d->CenterPoint()) + "\n";
    } else if (const auto* h = ON_Hatch::Cast(&g)) {
        t += "  " + std::to_string(h->LoopCount()) + (h->LoopCount() == 1 ? " loop" : " loops") + "\n";
    } else if (const auto* a = ON_Annotation::Cast(&g)) {
        const std::string text = utf8(a->PlainText());
        if (!text.empty()) t += "  \"" + text + "\"\n";
    }
    ON_BoundingBox box = g.BoundingBox();
    if (box.IsValid()) t += "  Bounding box: " + point(box.m_min) + " to " + point(box.m_max) + "\n";
    return t;
}

}  // namespace dn
