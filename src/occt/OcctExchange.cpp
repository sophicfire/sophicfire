// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// STEP and IGES files with OCCT (OcctExchange.h; docs/commands/step_iges.md).
#include "occt/OcctExchange.h"

#ifdef DNURBS_NO_CAD_EXCHANGE
// A build with OCCT but without its STEP and IGES libraries (CMakeLists.txt, DNURBS_CAD_EXCHANGE):
// nothing is installed, so Import and Export of these files say that this build cannot.
namespace dn::occt {

CadReadResult readCad(const std::string&, bool, const CadReadOptions&)
{
    CadReadResult r;
    r.why = "this build of Sophicfire has no STEP / IGES reader";
    return r;
}

CadWriteResult writeCad(const std::string&, bool, const std::vector<CadWriteItem>&, const CadWriteOptions&)
{
    CadWriteResult r;
    r.why = "this build of Sophicfire has no STEP / IGES writer";
    return r;
}

void installCadExchange() {}

}  // namespace dn::occt
#else

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

#include <APIHeaderSection_MakeHeader.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepLib.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Geom_Circle.hxx>
#include <Geom_Line.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <IGESCAFControl_Reader.hxx>
#include <IGESCAFControl_Writer.hxx>
#include <IGESData_GlobalSection.hxx>
#include <IGESData_IGESModel.hxx>
#include <Interface_HArray1OfHAsciiString.hxx>
#include <Interface_Static.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_PrinterOStream.hxx>
#include <Quantity_Color.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <ShapeFix_Shape.hxx>
#include <Standard_Failure.hxx>
#include <StepData_StepModel.hxx>
#include <TCollection_AsciiString.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TColStd_HSequenceOfExtendedString.hxx>
#include <TColStd_SequenceOfAsciiString.hxx>
#include <TDF_Label.hxx>
#include <TDF_LabelSequence.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_DataMapOfShapeInteger.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_LayerTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Pnt.hxx>

#include "occt/OcctConvert.h"

namespace dn::occt {

namespace {

std::string utf8(const TCollection_ExtendedString& s)
{
    std::string out(size_t(s.LengthOfCString()) + 1, '\0');
    Standard_PCharacter p = out.data();
    const int n = s.ToUTF8CString(p);
    out.resize(size_t(std::max(n, 0)));
    return out;
}

std::string upper(std::string s)
{
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// A name the file did not really give: OCCT's own stand-ins (the kind of shape, its translator's product name).
bool standIn(const std::string& name)
{
    static const char* const kinds[] = {"COMPOUND", "COMPSOLID", "SOLID", "SHELL", "FACE", "WIRE", "EDGE", "VERTEX", "SHAPE"};
    const std::string u = upper(name);
    for (const char* k : kinds)
        if (u == k) return true;
    return name.rfind("Open CASCADE", 0) == 0 || name.find_first_not_of(" \t") == std::string::npos;
}

ON_Color colourOf(const Quantity_Color& c)
{
    double r = 0, g = 0, b = 0;
    c.Values(r, g, b, Quantity_TOC_sRGB);
    auto v = [](double x) { return int(std::lround(std::clamp(x, 0.0, 1.0) * 255)); };
    return ON_Color(v(r), v(g), v(b));
}

ON_3dPoint pt(const gp_Pnt& p) { return ON_3dPoint(p.X(), p.Y(), p.Z()); }
ON_3dVector vec(const gp_Dir& d) { return ON_3dVector(d.X(), d.Y(), d.Z()); }

struct Attr {
    std::string name, layer;
    ON_Color colour = ON_Color::UnsetColor;
};

// An edge's curve as it lies in space (its location applied): a line, an arc or circle as they are, anything else as
// NURBS. Null for an edge with no 3D curve.
std::unique_ptr<ON_Curve> curveOf(const TopoDS_Edge& e)
{
    if (BRep_Tool::Degenerated(e)) return nullptr;
    double f = 0, l = 0;
    const Handle(Geom_Curve) c = BRep_Tool::Curve(e, f, l);
    if (c.IsNull() || !(l > f)) return nullptr;
    Handle(Geom_Curve) basis = c;
    while (!basis.IsNull() && basis->IsKind(STANDARD_TYPE(Geom_TrimmedCurve))) basis = Handle(Geom_TrimmedCurve)::DownCast(basis)->BasisCurve();
    std::unique_ptr<ON_Curve> out;
    if (!basis.IsNull() && basis->IsKind(STANDARD_TYPE(Geom_Line))) {
        out = std::make_unique<ON_LineCurve>(pt(c->Value(f)), pt(c->Value(l)));
    } else if (!basis.IsNull() && basis->IsKind(STANDARD_TYPE(Geom_Circle))) {
        const gp_Circ g = Handle(Geom_Circle)::DownCast(basis)->Circ();
        const ON_Plane plane(pt(g.Location()), vec(g.XAxis().Direction()), vec(g.YAxis().Direction()));
        const ON_Circle circle(plane, g.Radius());
        if (l - f >= 2 * ON_PI - 1e-10)
            out = std::make_unique<ON_ArcCurve>(circle);
        else {
            ON_Arc arc(circle, ON_Interval(f, l));
            if (arc.IsValid()) out = std::make_unique<ON_ArcCurve>(arc);
        }
    }
    if (!out) {
        ON_NurbsCurve n = toNurbsCurve(c, f, l);
        if (!n.IsValid()) return nullptr;
        out = std::make_unique<ON_NurbsCurve>(n);
    }
    if (e.Orientation() == TopAbs_REVERSED) out->Reverse();
    return out->IsValid() ? std::move(out) : nullptr;
}

struct Reading {
    CadReadResult& out;
    const CadReadOptions& opt;
    bool iges = false;
    Handle(XCAFDoc_ShapeTool) st;
    Handle(XCAFDoc_ColorTool) ct;
    Handle(XCAFDoc_LayerTool) lt;
    struct Loose {
        TopoDS_Face face;
        Attr attr;
    };
    std::vector<Loose> loose;     // faces of no shell, one to a label: sewn together at the end
    std::set<std::string> whys;   // why faces were lost

    void add(std::unique_ptr<ON_Geometry> g, const Attr& a)
    {
        CadPiece p;
        p.geometry = std::move(g);
        p.name = a.name;
        p.layer = a.layer;
        p.colour = a.colour;
        out.pieces.push_back(std::move(p));
    }

    Attr attrOf(const TDF_Label& l) const
    {
        Attr a;
        Handle(TDataStd_Name) n;
        if (l.FindAttribute(TDataStd_Name::GetID(), n)) {
            a.name = utf8(n->Get());
            if (standIn(a.name)) a.name.clear();
        }
        Quantity_Color c;
        if (XCAFDoc_ColorTool::GetColor(l, XCAFDoc_ColorSurf, c) || XCAFDoc_ColorTool::GetColor(l, XCAFDoc_ColorGen, c) || XCAFDoc_ColorTool::GetColor(l, XCAFDoc_ColorCurv, c))
            a.colour = colourOf(c);
        const Handle(TColStd_HSequenceOfExtendedString) layers = lt->GetLayers(l);
        if (!layers.IsNull() && layers->Length() > 0) {
            a.layer = utf8(layers->Value(1));
            // IGES has numbered levels, not named layers.
            if (iges && !a.layer.empty() && a.layer.find_first_not_of("0123456789") == std::string::npos) a.layer = "Level " + a.layer;
        }
        return a;
    }

    // What is said of a sub-shape (a solid inside a part's compound): its own label's words over the part's; with no
    // colour so far, the one colour all its coloured faces share.
    Attr attrFor(const TDF_Label& l, const TopoDS_Shape& sub, const Attr& base) const
    {
        Attr a = base;
        TDF_Label sl;
        if (st->FindSubShape(l, sub, sl)) {
            const Attr own = attrOf(sl);
            if (!own.name.empty()) a.name = own.name;
            if (own.colour != ON_Color::UnsetColor) a.colour = own.colour;
            if (!own.layer.empty()) a.layer = own.layer;
        }
        if (a.colour == ON_Color::UnsetColor && sub.ShapeType() != TopAbs_FACE) {
            bool any = false, same = true;
            ON_Color first = ON_Color::UnsetColor;
            for (TopExp_Explorer ex(sub, TopAbs_FACE); ex.More() && same; ex.Next()) {
                Quantity_Color c;
                if (!ct->GetColor(ex.Current(), XCAFDoc_ColorSurf, c) && !ct->GetColor(ex.Current(), XCAFDoc_ColorGen, c)) continue;
                const ON_Color got = colourOf(c);
                if (!any) first = got, any = true;
                else same = got == first;
            }
            if (any && same) a.colour = first;
        }
        return a;
    }

    // A solid, shell or face as polysurfaces. One that cannot be converted whole is mended by OCCT and tried again,
    // then taken face by face; faces that still cannot be brought in are counted with the reason.
    void brepPiece(const TopoDS_Shape& shape, const Attr& a)
    {
        std::string why;
        std::vector<std::unique_ptr<ON_Brep>> bs = toBreps(shape, why);
        if (bs.empty()) {
            try {
                ShapeFix_Shape fix(shape);
                fix.Perform();
                std::string again;
                bs = toBreps(fix.Shape(), again);
            } catch (const Standard_Failure&) {
            }
        }
        if (!bs.empty()) {
            for (auto& b : bs) add(std::move(b), a);
            return;
        }
        if (shape.ShapeType() == TopAbs_FACE) {
            ++out.facesLost;
            whys.insert(why.empty() ? "no reason given" : why);
            return;
        }
        int got = 0;
        for (TopExp_Explorer ex(shape, TopAbs_FACE); ex.More(); ex.Next()) {
            std::string w;
            std::vector<std::unique_ptr<ON_Brep>> fb = toBreps(ex.Current(), w);
            if (fb.empty()) {
                try {
                    ShapeFix_Shape fix(ex.Current());
                    fix.Perform();
                    std::string again;
                    fb = toBreps(fix.Shape(), again);
                } catch (const Standard_Failure&) {
                }
            }
            if (fb.empty()) {
                ++out.facesLost;
                whys.insert(w.empty() ? (why.empty() ? "no reason given" : why) : w);
                continue;
            }
            for (auto& b : fb) add(std::move(b), a), ++got;
        }
        if (got) ++out.splitShapes;
    }

    // Faces of no shell joined where their edges meet; a closed result becomes a solid.
    void sew(std::vector<Loose>& faces)
    {
        if (faces.empty()) return;
        if (faces.size() < 2 || !opt.sew) {
            for (const Loose& f : faces) brepPiece(f.face, f.attr);
            return;
        }
        try {
            Bnd_Box box;
            for (const Loose& f : faces) BRepBndLib::Add(f.face, box);
            const double size = box.IsVoid() ? 1.0 : std::sqrt(box.SquareExtent());
            BRepBuilderAPI_Sewing sewing(std::clamp(1e-6 * size, 1e-3, 0.1));
            for (const Loose& f : faces) sewing.Add(f.face);
            sewing.Perform();
            const TopoDS_Shape res = sewing.SewedShape();
            if (res.IsNull()) throw Standard_Failure("nothing sewn");
            TopTools_DataMapOfShapeInteger from;
            for (size_t i = 0; i < faces.size(); ++i) {
                const TopoDS_Shape m = sewing.IsModified(faces[i].face) ? sewing.Modified(faces[i].face) : TopoDS_Shape(faces[i].face);
                if (!m.IsNull() && !from.IsBound(m)) from.Bind(m, int(i));
            }
            auto attrOf = [&](const TopoDS_Shape& s) {
                for (TopExp_Explorer ex(s, TopAbs_FACE); ex.More(); ex.Next())
                    if (from.IsBound(ex.Current())) return faces[size_t(from.Find(ex.Current()))].attr;
                return faces.front().attr;
            };
            for (TopExp_Explorer ex(res, TopAbs_SHELL); ex.More(); ex.Next()) {
                int n = 0;
                for (TopExp_Explorer fx(ex.Current(), TopAbs_FACE); fx.More(); fx.Next()) ++n;
                if (n >= 2) out.sewnFaces += n;
                TopoDS_Shape piece = ex.Current();
                if (BRep_Tool::IsClosed(ex.Current())) {
                    BRepBuilderAPI_MakeSolid mk(TopoDS::Shell(ex.Current()));
                    if (mk.IsDone()) {
                        TopoDS_Solid so = mk.Solid();
                        BRepLib::OrientClosedSolid(so);
                        piece = so;
                    }
                }
                brepPiece(piece, attrOf(ex.Current()));
            }
            for (TopExp_Explorer ex(res, TopAbs_FACE, TopAbs_SHELL); ex.More(); ex.Next()) brepPiece(ex.Current(), attrOf(ex.Current()));
        } catch (const Standard_Failure&) {
            for (const Loose& f : faces) brepPiece(f.face, f.attr);  // as they are
        }
    }

    void wirePiece(const TopoDS_Wire& w, const Attr& a)
    {
        std::vector<std::unique_ptr<ON_Curve>> segs;
        int edges = 0;
        for (TopExp_Explorer ex(w, TopAbs_EDGE); ex.More(); ex.Next())
            if (!BRep_Tool::Degenerated(TopoDS::Edge(ex.Current()))) ++edges;
        for (BRepTools_WireExplorer we(w); we.More(); we.Next())
            if (auto c = curveOf(we.Current())) segs.push_back(std::move(c));
        if (int(segs.size()) != edges) {  // not one run of edges: each edge by itself
            for (TopExp_Explorer ex(w, TopAbs_EDGE); ex.More(); ex.Next())
                if (auto c = curveOf(TopoDS::Edge(ex.Current()))) add(std::move(c), a);
            return;
        }
        if (segs.empty()) return;
        if (segs.size() == 1) return add(std::move(segs.front()), a);
        const bool lines = std::all_of(segs.begin(), segs.end(), [](const auto& c) { return ON_LineCurve::Cast(c.get()) != nullptr; });
        if (lines) {
            ON_Polyline pl;
            pl.Append(segs.front()->PointAtStart());
            for (const auto& c : segs) pl.Append(c->PointAtEnd());
            auto plc = std::make_unique<ON_PolylineCurve>(pl);
            if (plc->IsValid()) return add(std::move(plc), a);
        }
        auto pc = std::make_unique<ON_PolyCurve>();
        std::vector<ON_Curve*> raw;
        for (auto& c : segs) raw.push_back(c->DuplicateCurve());
        bool joined = true;
        for (ON_Curve* c : raw) joined = pc->AppendAndMatch(c) && joined;
        if (joined && pc->IsValid()) return add(std::move(pc), a);
        pc.reset();  // (owns the copies it took; the rest:)
        for (auto& c : segs) add(std::move(c), a);
    }

    // What a label's shape holds: solids, shells of no solid, faces of no shell, wires of no face, edges of no wire,
    // vertices of no edge, each put where `loc` says.
    void emit(const TDF_Label& l, const TopoDS_Shape& s, const TopLoc_Location& loc, const Attr& base)
    {
        auto moved = [&](const TopoDS_Shape& sub) { return loc.IsIdentity() ? sub : sub.Moved(loc); };
        for (TopExp_Explorer ex(s, TopAbs_SOLID); ex.More(); ex.Next()) brepPiece(moved(ex.Current()), attrFor(l, ex.Current(), base));
        for (TopExp_Explorer ex(s, TopAbs_SHELL, TopAbs_SOLID); ex.More(); ex.Next()) brepPiece(moved(ex.Current()), attrFor(l, ex.Current(), base));
        std::vector<Loose> here;
        for (TopExp_Explorer ex(s, TopAbs_FACE, TopAbs_SHELL); ex.More(); ex.Next())
            here.push_back({TopoDS::Face(moved(ex.Current())), attrFor(l, ex.Current(), base)});
        if (here.size() == 1) loose.push_back(std::move(here.front()));
        else sew(here);
        for (TopExp_Explorer ex(s, TopAbs_WIRE, TopAbs_FACE); ex.More(); ex.Next()) wirePiece(TopoDS::Wire(moved(ex.Current())), attrFor(l, ex.Current(), base));
        // Edges of no wire: those of one part that meet end to end are one curve (a polyline or a joined curve written to
        // STEP comes back as its pieces side by side).
        std::vector<TopoDS_Shape> free;
        for (TopExp_Explorer ex(s, TopAbs_EDGE, TopAbs_WIRE); ex.More(); ex.Next()) free.push_back(ex.Current());
        bool chained = false;
        if (free.size() > 1) {
            try {
                Handle(TopTools_HSequenceOfShape) in = new TopTools_HSequenceOfShape, wires = new TopTools_HSequenceOfShape;
                Bnd_Box box;
                for (const TopoDS_Shape& e : free) in->Append(moved(e)), BRepBndLib::Add(e, box);
                const double size = box.IsVoid() ? 1.0 : std::sqrt(box.SquareExtent());
                ShapeAnalysis_FreeBounds::ConnectEdgesToWires(in, std::clamp(1e-7 * size, 1e-7, 1e-3), Standard_False, wires);
                if (!wires.IsNull() && wires->Length() > 0) {
                    const Attr a = attrFor(l, free.front(), base);
                    for (int i = 1; i <= wires->Length(); ++i) wirePiece(TopoDS::Wire(wires->Value(i)), a);
                    chained = true;
                }
            } catch (const Standard_Failure&) {
            }
        }
        if (!chained)
            for (const TopoDS_Shape& e : free)
                if (auto c = curveOf(TopoDS::Edge(moved(e)))) add(std::move(c), attrFor(l, e, base));
        for (TopExp_Explorer ex(s, TopAbs_VERTEX, TopAbs_EDGE); ex.More(); ex.Next())
            add(std::make_unique<ON_Point>(pt(BRep_Tool::Pnt(TopoDS::Vertex(moved(ex.Current()))))), attrFor(l, ex.Current(), base));
    }

    // A label of the file's tree: an instance of a part (its place and what the instance says go down), an assembly
    // (its colour and layer go down, not its name), or a part.
    void walk(const TDF_Label& l, const TopLoc_Location& loc, const Attr& above, int depth)
    {
        if (depth > 64) return;
        const Attr own = attrOf(l);
        Attr a = above;
        if (XCAFDoc_ShapeTool::IsReference(l)) {
            TDF_Label ref;
            if (!XCAFDoc_ShapeTool::GetReferredShape(l, ref)) return;
            // What the instance says wins over what the part says (one part shown in two colours).
            if (!own.name.empty()) a.name = own.name;
            if (own.colour != ON_Color::UnsetColor) a.colour = own.colour;
            if (!own.layer.empty()) a.layer = own.layer;
            walk(ref, loc * XCAFDoc_ShapeTool::GetLocation(l), a, depth + 1);
            return;
        }
        if (!own.name.empty()) a.name = own.name;  // the part's own name over its instance's
        if (a.colour == ON_Color::UnsetColor) a.colour = own.colour;
        if (a.layer.empty()) a.layer = own.layer;
        if (XCAFDoc_ShapeTool::IsAssembly(l)) {
            TDF_LabelSequence parts;
            XCAFDoc_ShapeTool::GetComponents(l, parts);
            Attr down = a;
            down.name.clear();
            for (int i = 1; i <= parts.Length(); ++i) walk(parts.Value(i), loc, down, depth + 1);
            return;
        }
        const TopoDS_Shape s = XCAFDoc_ShapeTool::GetShape(l);
        if (!s.IsNull()) emit(l, s, loc, a);
    }
};

// The unit's name as these files' writers take it, and its length in metres; null for a unit they cannot name.
const char* unitCode(ON::LengthUnitSystem u, double& metres)
{
    switch (u) {
    case ON::LengthUnitSystem::Microns: metres = 1e-6; return "UM";
    case ON::LengthUnitSystem::Millimeters: metres = 1e-3; return "MM";
    case ON::LengthUnitSystem::Centimeters: metres = 1e-2; return "CM";
    case ON::LengthUnitSystem::Meters: metres = 1; return "M";
    case ON::LengthUnitSystem::Kilometers: metres = 1e3; return "KM";
    case ON::LengthUnitSystem::Microinches: metres = 2.54e-8; return "UIN";
    case ON::LengthUnitSystem::Mils: metres = 2.54e-5; return "MIL";
    case ON::LengthUnitSystem::Inches: metres = 0.0254; return "INCH";
    case ON::LengthUnitSystem::Feet: metres = 0.3048; return "FT";
    case ON::LengthUnitSystem::Miles: metres = 1609.344; return "MI";
    default: metres = 1e-3; return nullptr;
    }
}

TopoDS_Shape curveShape(const ON_Curve& c, std::string& why)
{
    auto p = [](const ON_3dPoint& q) { return gp_Pnt(q.x, q.y, q.z); };
    auto edgeOf = [&](const ON_Curve& seg) -> TopoDS_Shape {
        if (const auto* ln = ON_LineCurve::Cast(&seg)) {
            if (ln->m_line.Length() <= 0) return {};
            BRepBuilderAPI_MakeEdge mk(p(ln->m_line.from), p(ln->m_line.to));
            return mk.IsDone() ? TopoDS_Shape(mk.Edge()) : TopoDS_Shape();
        }
        if (const auto* ac = ON_ArcCurve::Cast(&seg)) {
            const ON_Arc& a = ac->m_arc;
            const gp_Ax2 ax(p(a.plane.origin), gp_Dir(a.plane.zaxis.x, a.plane.zaxis.y, a.plane.zaxis.z), gp_Dir(a.plane.xaxis.x, a.plane.xaxis.y, a.plane.xaxis.z));
            const gp_Circ circ(ax, a.radius);
            const ON_Interval ang = a.DomainRadians();
            BRepBuilderAPI_MakeEdge mk = a.IsCircle() ? BRepBuilderAPI_MakeEdge(circ) : BRepBuilderAPI_MakeEdge(circ, ang[0], ang[1]);
            return mk.IsDone() ? TopoDS_Shape(mk.Edge()) : TopoDS_Shape();
        }
        ON_NurbsCurve n;
        if (!seg.GetNurbForm(n) || !n.IsValid()) return {};
        if (n.Dimension() != 3) n.ChangeDimension(3);
        const Handle(Geom_BSplineCurve) bc = toBSplineCurve(n);
        if (bc.IsNull()) return {};
        BRepBuilderAPI_MakeEdge mk(bc);
        return mk.IsDone() ? TopoDS_Shape(mk.Edge()) : TopoDS_Shape();
    };
    // The pieces in order: a polyline's sides, a polycurve's segments, else the curve itself.
    std::vector<TopoDS_Shape> edges;
    bool whole = true;
    std::function<void(const ON_Curve&)> take = [&](const ON_Curve& seg) {
        if (const auto* pl = ON_PolylineCurve::Cast(&seg)) {
            for (int i = 0; i + 1 < pl->m_pline.Count(); ++i) {
                if (pl->m_pline[i].DistanceTo(pl->m_pline[i + 1]) <= 0) continue;
                BRepBuilderAPI_MakeEdge mk(p(pl->m_pline[i]), p(pl->m_pline[i + 1]));
                if (mk.IsDone()) edges.push_back(mk.Edge());
                else whole = false;
            }
            return;
        }
        if (const auto* pc = ON_PolyCurve::Cast(&seg)) {
            for (int i = 0; i < pc->Count(); ++i)
                if (const ON_Curve* s = pc->SegmentCurve(i)) take(*s);
            return;
        }
        const TopoDS_Shape e = edgeOf(seg);
        if (e.IsNull()) whole = false;
        else edges.push_back(e);
    };
    take(c);
    if (edges.empty() || !whole) {
        why = "a curve that has no form these files take";
        return {};
    }
    if (edges.size() == 1) return edges.front();
    BRepBuilderAPI_MakeWire mk;
    bool ok = true;
    for (const TopoDS_Shape& e : edges) {
        mk.Add(TopoDS::Edge(e));
        if (!mk.IsDone()) {
            ok = false;
            break;
        }
    }
    if (ok) return mk.Wire();
    TopoDS_Compound all;  // pieces that do not meet end to end: written side by side
    BRep_Builder bb;
    bb.MakeCompound(all);
    for (const TopoDS_Shape& e : edges) bb.Add(all, e);
    return all;
}

std::string failure(const Standard_Failure& e)
{
    const char* m = e.GetMessageString();
    return std::string("OCCT: ") + (m && *m ? m : "an error with no message");
}

}  // namespace

CadReadResult readCad(const std::string& path, bool iges, const CadReadOptions& options)
{
    CadReadResult out;
    try {
        Interface_Static::SetCVal("xstep.cascade.unit", "MM");
        Handle(TDocStd_Document) doc = new TDocStd_Document("MDTV-XCAF");
        XCAFDoc_DocumentTool::SetLengthUnit(doc, 1e-3);  // the shapes come in millimeters
        if (!iges) {
            STEPCAFControl_Reader r;
            r.SetColorMode(true);
            r.SetNameMode(true);
            r.SetLayerMode(true);
            if (r.ReadFile(path.c_str()) != IFSelect_RetDone) {
                out.why = "it is not a STEP file that can be read (damaged, cut short, or another kind of file)";
                return out;
            }
            out.format = "STEP";
            try {
                const Handle(StepData_StepModel) model = r.Reader().StepModel();
                if (!model.IsNull()) {
                    APIHeaderSection_MakeHeader h(model);
                    const Handle(Interface_HArray1OfHAsciiString) ids = h.SchemaIdentifiers();
                    if (!ids.IsNull() && ids->Length() > 0 && !ids->Value(ids->Lower()).IsNull()) {
                        const std::string s = upper(ids->Value(ids->Lower())->ToCString());
                        if (s.find("AP242") != std::string::npos) out.format = "STEP AP242";
                        else if (s.find("AUTOMOTIVE_DESIGN") != std::string::npos) out.format = "STEP AP214";
                        else if (s.find("CONFIG_CONTROL") != std::string::npos || s.find("AP203") != std::string::npos) out.format = "STEP AP203";
                    }
                }
                TColStd_SequenceOfAsciiString lengths, angles, solids;
                r.ChangeReader().FileUnits(lengths, angles, solids);
                if (lengths.Length() > 0) out.fileUnits = lengths.First().ToCString();
            } catch (const Standard_Failure&) {
            }
            if (!r.Transfer(doc)) {
                out.why = "nothing in it could be turned into shapes";
                return out;
            }
        } else {
            IGESCAFControl_Reader r;
            r.SetColorMode(true);
            r.SetNameMode(true);
            r.SetLayerMode(true);
            if (r.ReadFile(path.c_str()) != IFSelect_RetDone) {
                out.why = "it is not an IGES file that can be read (damaged, cut short, or another kind of file)";
                return out;
            }
            out.format = "IGES";
            try {
                const Handle(IGESData_IGESModel) model = r.IGESModel();
                if (!model.IsNull()) {
                    const Handle(TCollection_HAsciiString) unit = model->GlobalSection().UnitName();
                    if (!unit.IsNull()) out.fileUnits = unit->ToCString();
                }
            } catch (const Standard_Failure&) {
            }
            if (!r.Transfer(doc)) {
                out.why = "nothing in it could be turned into shapes";
                return out;
            }
        }
        Reading rd{out, options, iges, XCAFDoc_DocumentTool::ShapeTool(doc->Main()), XCAFDoc_DocumentTool::ColorTool(doc->Main()),
                   XCAFDoc_DocumentTool::LayerTool(doc->Main()), {}, {}};
        TDF_LabelSequence roots;
        rd.st->GetFreeShapes(roots);
        for (int i = 1; i <= roots.Length(); ++i) rd.walk(roots.Value(i), TopLoc_Location(), Attr{}, 0);
        rd.sew(rd.loose);
        if (!rd.whys.empty()) {
            std::string n = "Why faces were lost:";
            int k = 0;
            for (const std::string& w : rd.whys) {
                if (k == 3) {
                    n += " (and " + std::to_string(rd.whys.size() - 3) + " more reasons)";
                    break;
                }
                n += (k++ ? "; " : " ") + w;
            }
            out.notes.push_back(n + ".");
        }
        out.units = ON::LengthUnitSystem::Millimeters;
        out.ok = true;
    } catch (const Standard_Failure& e) {
        out.ok = false;
        out.why = failure(e);
        out.pieces.clear();
    } catch (const std::exception& e) {
        out.ok = false;
        out.why = std::string("an error while reading: ") + e.what();
        out.pieces.clear();
    }
    return out;
}

CadWriteResult writeCad(const std::string& path, bool iges, const std::vector<CadWriteItem>& items, const CadWriteOptions& options)
{
    CadWriteResult out;
    try {
        double metres = 1e-3;
        const char* code = unitCode(options.units, metres);
        double scale = 1;
        if (!code) {
            code = "MM";
            // No unit at all: the numbers are written as millimeters, as they are. Another unit: scaled into millimeters.
            if (options.units != ON::LengthUnitSystem::None && options.units != ON::LengthUnitSystem::Unset) {
                scale = ON::UnitScale(options.units, ON::LengthUnitSystem::Millimeters);
                out.scaledTo = ON::LengthUnitSystem::Millimeters;
            }
        }
        Handle(TDocStd_Document) doc = new TDocStd_Document("MDTV-XCAF");
        XCAFDoc_DocumentTool::SetLengthUnit(doc, metres);
        const Handle(XCAFDoc_ShapeTool) st = XCAFDoc_DocumentTool::ShapeTool(doc->Main());
        const Handle(XCAFDoc_ColorTool) ct = XCAFDoc_DocumentTool::ColorTool(doc->Main());
        const Handle(XCAFDoc_LayerTool) lt = XCAFDoc_DocumentTool::LayerTool(doc->Main());
        for (size_t i = 0; i < items.size(); ++i) {
            const CadWriteItem& it = items[i];
            if (!it.geometry) {
                out.failed.push_back({int(i), "nothing to write"});
                continue;
            }
            std::unique_ptr<ON_Geometry> scaled;
            const ON_Geometry* g = it.geometry;
            if (scale != 1) {
                scaled.reset(g->Duplicate());
                if (!scaled || !scaled->Transform(ON_Xform::DiagonalTransformation(scale))) {
                    out.failed.push_back({int(i), "could not be scaled into millimeters"});
                    continue;
                }
                g = scaled.get();
            }
            std::string why;
            TopoDS_Shape s;
            const bool curve = ON_Curve::Cast(g) != nullptr;
            if (const auto* b = ON_Brep::Cast(g)) s = toShape(*b, why);
            else if (const auto* c = ON_Curve::Cast(g)) s = curveShape(*c, why);
            else if (const auto* p = ON_Point::Cast(g)) s = BRepBuilderAPI_MakeVertex(gp_Pnt(p->point.x, p->point.y, p->point.z)).Vertex();
            else why = "not a polysurface, curve or point";
            if (s.IsNull()) {
                out.failed.push_back({int(i), why.empty() ? "a polysurface OCCT could not take" : "a polysurface OCCT could not take (" + why + ")"});
                if (curve || ON_Point::Cast(g)) out.failed.back().second = why.empty() ? "could not be written" : why;
                continue;
            }
            const TDF_Label l = st->AddShape(s, Standard_False);
            if (l.IsNull()) {
                out.failed.push_back({int(i), "OCCT would not take the shape"});
                continue;
            }
            if (!it.name.empty()) TDataStd_Name::Set(l, TCollection_ExtendedString(it.name.c_str(), Standard_True));
            if (it.colour != ON_Color::UnsetColor) {
                const Quantity_Color c(it.colour.Red() / 255.0, it.colour.Green() / 255.0, it.colour.Blue() / 255.0, Quantity_TOC_sRGB);
                ct->SetColor(l, c, XCAFDoc_ColorGen);
                ct->SetColor(l, c, curve ? XCAFDoc_ColorCurv : XCAFDoc_ColorSurf);
            }
            if (!it.layer.empty()) lt->SetLayer(l, TCollection_ExtendedString(it.layer.c_str(), Standard_True));
            ++out.written;
        }
        if (!out.written) {
            out.why = "none of the objects could be made a shape to write" + (out.failed.empty() ? std::string() : " (" + out.failed.front().second + ")");
            return out;
        }
        st->UpdateAssemblies();
        Interface_Static::SetCVal("xstep.cascade.unit", code);
        bool done = false;
        if (!iges) {
            Interface_Static::SetCVal("write.step.unit", code);
            const std::string schema = upper(options.schema);
            Interface_Static::SetCVal("write.step.schema", schema == "AP242" ? "AP242DIS" : schema == "AP203" ? "AP203" : "AP214IS");
            out.format = schema == "AP242" ? "STEP AP242" : schema == "AP203" ? "STEP AP203" : "STEP AP214";
            STEPCAFControl_Writer w;
            w.SetColorMode(true);
            w.SetNameMode(true);
            w.SetLayerMode(true);
            if (w.Transfer(doc, STEPControl_AsIs)) {
                try {
                    APIHeaderSection_MakeHeader h(w.ChangeWriter().Model());
                    h.SetOriginatingSystem(new TCollection_HAsciiString("Sophicfire"));
                } catch (const Standard_Failure&) {
                }
                done = w.Write(path.c_str()) == IFSelect_RetDone;
            }
        } else {
            Interface_Static::SetCVal("write.iges.unit", code);
            Interface_Static::SetIVal("write.iges.brep.mode", 0);  // solids as trimmed surfaces: what most programs read
            out.format = "IGES 5.3";
            IGESCAFControl_Writer w;
            w.SetColorMode(true);
            w.SetNameMode(true);
            w.SetLayerMode(true);
            if (w.Transfer(doc)) {
                w.ComputeModel();
                done = w.Write(path.c_str());
            }
        }
        Interface_Static::SetCVal("xstep.cascade.unit", "MM");
        Interface_Static::SetCVal("write.step.unit", "MM");
        Interface_Static::SetCVal("write.iges.unit", "MM");
        if (!done) {
            out.why = "OCCT could not write " + path + " (the folder may not be writable)";
            return out;
        }
        out.ok = true;
    } catch (const Standard_Failure& e) {
        out.ok = false;
        out.why = failure(e);
    } catch (const std::exception& e) {
        out.ok = false;
        out.why = std::string("an error while writing: ") + e.what();
    }
    return out;
}

void installCadExchange()
{
    // OCCT's readers and writers print their progress to the standard output: not wanted there (a headless program's
    // output is read by others).
    Message::DefaultMessenger()->RemovePrinters(STANDARD_TYPE(Message_PrinterOStream));
    setCadExchange(readCad, writeCad);
}

}  // namespace dn::occt

#endif  // DNURBS_NO_CAD_EXCHANGE
