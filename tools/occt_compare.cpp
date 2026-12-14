// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The hard cases of docs/commands/occt_boolean_fillet.md (rows 2-9 and a few more) run through DNURBS's own solid
// algorithms and through OCCT (on the same breps, converted with src/occt). Prints a Markdown table for section 6.
//
//   dnurbs_occt_compare [filter]     (only the cases whose name contains `filter`)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include <BRepAlgoAPI_Common.hxx>
#include <BRepTools.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <Standard_Failure.hxx>
#include <TopTools_ListOfShape.hxx>

#include "core/Boolean.h"
#include "core/File3dm.h"
#include "core/FilletEdge.h"
#include "core/Measure.h"
#include "core/MoveFace.h"
#include "occt/OcctConvert.h"
#include "occt/occt_shapes.h"

using namespace occt_shapes;

namespace {

struct Outcome {
    bool ran = false;        // the algorithm gave a result
    bool solid = false;      // valid closed solid(s) (for OCCT: checker passes, closed, and back in openNURBS valid solids)
    int pieces = 0, faces = 0, edges = 0;
    double volume = 0, ms = 0;
    std::string note;
};

struct Case {
    std::string row, name;
    double expected;   // the right volume (0: not known)
    double volTol;     // relative
    std::function<Outcome()> dnurbs, occt;
    std::function<Outcome()> native;  // OCCT on its own primitives (analytic surfaces), where that can be built
};

double now()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

Outcome ofBreps(const std::vector<const ON_Brep*>& bs)
{
    Outcome o;
    o.ran = !bs.empty();
    o.solid = o.ran;
    for (const ON_Brep* b : bs) {
        o.solid = o.solid && b->IsValid() && b->IsSolid();
        o.faces += b->m_F.Count();
        o.edges += b->m_E.Count();
        o.volume += dn::brepVolume(*b).value;
    }
    o.pieces = int(bs.size());
    return o;
}

Outcome dnBoolean(const dn::BooleanResult& r, double ms)
{
    std::vector<const ON_Brep*> bs;
    for (const auto& b : r.breps) bs.push_back(b.get());
    Outcome o = ofBreps(bs);
    o.ms = ms;
    if (!r.error.empty()) {
        o.ran = false;
        o.note = r.error;
    }
    return o;
}

Outcome dnFillet(const dn::FilletResult& r, double ms, size_t asked)
{
    Outcome o;
    if (r.brep) o = ofBreps({r.brep.get()});
    o.ms = ms;
    if (!r.failed.empty()) {
        o.ran = false;  // not all the edges asked for
        o.note = std::to_string(r.failed.size()) + "/" + std::to_string(asked) + " edges failed" +
                 (r.why.empty() ? "" : ": " + r.why[0]);
    }
    return o;
}

// An OCCT result: checked by OCCT, then brought back into openNURBS (the way the app would store it).
Outcome occtResult(const TopoDS_Shape& s, double ms)
{
    Outcome o;
    o.ms = ms;
    o.ran = !s.IsNull();
    if (!o.ran) return o;
    const bool valid = dn::occt::shapeValid(s), closed = dn::occt::shapeClosedSolid(s);
    std::string why;
    auto back = dn::occt::toBreps(s, why);
    std::vector<const ON_Brep*> bs;
    for (const auto& b : back) bs.push_back(b.get());
    o.faces = dn::occt::shapeFaceCount(s);
    o.edges = dn::occt::shapeEdgeCount(s);
    o.volume = dn::occt::shapeVolume(s);
    o.pieces = int(back.size());
    bool backSolid = !back.empty();
    for (const ON_Brep* b : bs) backSolid = backSolid && b->IsValid() && b->IsSolid();
    o.solid = valid && closed && backSolid;
    if (!valid) o.note = "OCCT checker: invalid";
    else if (!closed) o.note = "not closed";
    else if (!backSolid) o.note = "back to openNURBS: " + (why.empty() ? std::string("not a valid solid") : why);
    return o;
}

TopoDS_Shape conv(const ON_Brep& b, std::vector<TopoDS_Edge>* edges = nullptr, std::vector<TopoDS_Face>* faces = nullptr)
{
    std::string why;
    TopoDS_Shape s = dn::occt::toShape(b, why, edges, faces);
    if (s.IsNull()) std::fprintf(stderr, "conversion failed: %s\n", why.c_str());
    return s;
}

template <class F>
Outcome occtRun(F&& f)
{
    try {
        return f();
    } catch (const Standard_Failure& e) {
        Outcome o;
        o.note = std::string("OCCT exception: ") + e.GetMessageString();
        return o;
    }
}

enum class Op { Fuse, Cut, Common };

Outcome occtBoolean(const ON_Brep& a, const ON_Brep& b, Op op)
{
    return occtRun([&] {
        const TopoDS_Shape sa = conv(a), sb = conv(b);
        const double t0 = now();
        TopoDS_Shape r;
        bool done = false;
        if (op == Op::Fuse) {
            BRepAlgoAPI_Fuse f(sa, sb);
            done = f.IsDone();
            if (done) {
                f.SimplifyResult();
                r = f.Shape();
            }
        } else if (op == Op::Cut) {
            BRepAlgoAPI_Cut f(sa, sb);
            done = f.IsDone();
            if (done) {
                f.SimplifyResult();
                r = f.Shape();
            }
        } else {
            BRepAlgoAPI_Common f(sa, sb);
            done = f.IsDone();
            if (done) {
                f.SimplifyResult();
                r = f.Shape();
            }
        }
        Outcome o = occtResult(done ? r : TopoDS_Shape(), now() - t0);
        if (!done) o.note = "not done";
        return o;
    });
}

Outcome dnBool2(const ON_Brep& a, const ON_Brep& b, dn::BooleanOp op)
{
    const double t0 = now();
    dn::BooleanResult r = dn::booleanSolids(a, b, op, kTol);
    return dnBoolean(r, now() - t0);
}

// OCCT fillet: radius per edge (r1 == r2) or growing from r1 to r2 along it.
Outcome occtFillet(const ON_Brep& b, const std::vector<int>& edges, double r1, double r2)
{
    return occtRun([&] {
        std::vector<TopoDS_Edge> E;
        const TopoDS_Shape s = conv(b, &E);
        const double t0 = now();
        BRepFilletAPI_MakeFillet mf(s);
        for (int e : edges) {
            if (r1 == r2)
                mf.Add(r1, E[size_t(e)]);
            else
                mf.Add(r1, r2, E[size_t(e)]);
        }
        mf.Build();
        Outcome o = occtResult(mf.IsDone() ? mf.Shape() : TopoDS_Shape(), now() - t0);
        if (!mf.IsDone()) o.note = "not done (" + std::to_string(mf.NbFaultyContours()) + " faulty contours)";
        return o;
    });
}

Outcome occtChamfer(const ON_Brep& b, const std::vector<int>& edges, double d)
{
    return occtRun([&] {
        std::vector<TopoDS_Edge> E;
        const TopoDS_Shape s = conv(b, &E);
        const double t0 = now();
        BRepFilletAPI_MakeChamfer mc(s);
        for (int e : edges) mc.Add(d, E[size_t(e)]);
        mc.Build();
        Outcome o = occtResult(mc.IsDone() ? mc.Shape() : TopoDS_Shape(), now() - t0);
        if (!mc.IsDone()) o.note = "not done";
        return o;
    });
}

Outcome occtShell(const ON_Brep& b, const std::vector<int>& open, double t)
{
    return occtRun([&] {
        std::vector<TopoDS_Face> F;
        const TopoDS_Shape s = conv(b, nullptr, &F);
        TopTools_ListOfShape faces;
        for (int f : open) faces.Append(F[size_t(f)]);
        const double t0 = now();
        BRepOffsetAPI_MakeThickSolid mk;
        mk.MakeThickSolidByJoin(s, faces, -t, 1e-3);
        mk.Build();
        Outcome o = occtResult(mk.IsDone() ? mk.Shape() : TopoDS_Shape(), now() - t0);
        if (!mk.IsDone()) o.note = "not done";
        return o;
    });
}

// OCCT's own primitives.
TopoDS_Shape nBox(double x0, double y0, double z0, double x1, double y1, double z1)
{
    return BRepPrimAPI_MakeBox(gp_Pnt(x0, y0, z0), gp_Pnt(x1, y1, z1)).Shape();
}
TopoDS_Shape nCyl(const ON_3dPoint& o, const ON_3dVector& d, double r, double h)
{
    return BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(o.x, o.y, o.z), gp_Dir(d.x, d.y, d.z)), r, h).Shape();
}
TopoDS_Shape nSphere(const ON_3dPoint& c, double r) { return BRepPrimAPI_MakeSphere(gp_Pnt(c.x, c.y, c.z), r).Shape(); }

Outcome nBool(const TopoDS_Shape& a, const TopoDS_Shape& b, Op op)
{
    return occtRun([&] {
        const double t0 = now();
        TopoDS_Shape r;
        if (op == Op::Fuse) {
            BRepAlgoAPI_Fuse f(a, b);
            if (f.IsDone()) f.SimplifyResult(), r = f.Shape();
        } else if (op == Op::Cut) {
            BRepAlgoAPI_Cut f(a, b);
            if (f.IsDone()) f.SimplifyResult(), r = f.Shape();
        } else {
            BRepAlgoAPI_Common f(a, b);
            if (f.IsDone()) f.SimplifyResult(), r = f.Shape();
        }
        return occtResult(r, now() - t0);
    });
}

// Edges of an OCCT shape whose ends and middle satisfy `pred`.
template <class Pred>
std::vector<TopoDS_Edge> nEdges(const TopoDS_Shape& s, Pred pred)
{
    std::vector<TopoDS_Edge> out;
    TopTools_IndexedMapOfShape m;
    TopExp::MapShapes(s, TopAbs_EDGE, m);
    for (int i = 1; i <= m.Extent(); ++i) {
        const TopoDS_Edge& e = TopoDS::Edge(m(i));
        double f, l;
        Handle(Geom_Curve) c = BRep_Tool::Curve(e, f, l);
        if (c.IsNull()) continue;
        auto ok = [&](double t) {
            const gp_Pnt p = c->Value(t);
            return pred(ON_3dPoint(p.X(), p.Y(), p.Z()));
        };
        if (ok(f) && ok(l) && ok(0.5 * (f + l))) out.push_back(e);
    }
    return out;
}

Outcome nFillet(const TopoDS_Shape& s, const std::vector<TopoDS_Edge>& es, double r)
{
    return occtRun([&] {
        const double t0 = now();
        BRepFilletAPI_MakeFillet mf(s);
        for (const auto& e : es) mf.Add(r, e);
        mf.Build();
        return occtResult(mf.IsDone() ? mf.Shape() : TopoDS_Shape(), now() - t0);
    });
}

Outcome nShell(const TopoDS_Shape& s, double t)
{
    return occtRun([&] {
        // The top face: the one whose middle is highest.
        TopTools_ListOfShape faces;
        TopoDS_Face top;
        double z = -1e300;
        for (TopExp_Explorer fx(s, TopAbs_FACE); fx.More(); fx.Next()) {
            const TopoDS_Face& f = TopoDS::Face(fx.Current());
            double u0, u1, v0, v1;
            BRepTools::UVBounds(f, u0, u1, v0, v1);
            const gp_Pnt p = BRep_Tool::Surface(f)->Value(0.5 * (u0 + u1), 0.5 * (v0 + v1));
            if (p.Z() > z) z = p.Z(), top = f;
        }
        faces.Append(top);
        const double t0 = now();
        BRepOffsetAPI_MakeThickSolid mk;
        mk.MakeThickSolidByJoin(s, faces, -t, 1e-3);
        mk.Build();
        return occtResult(mk.IsDone() ? mk.Shape() : TopoDS_Shape(), now() - t0);
    });
}

// Union of spheres: the true volume by counting grid points (each sphere is exact, so only the grid's error).
double sphereUnionVolume(const std::vector<std::pair<ON_3dPoint, double>>& ss, double lo, double hi)
{
    const int n = 300;
    const double h = (hi - lo) / n;
    long inside = 0;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            for (int k = 0; k < n; ++k) {
                const ON_3dPoint p(lo + (i + 0.5) * h, lo + (j + 0.5) * h, lo + (k + 0.5) * h);
                for (const auto& [c, r] : ss)
                    if (p.DistanceTo(c) < r) {
                        ++inside;
                        break;
                    }
            }
    return inside * h * h * h;
}

const double pi = ON_PI;

std::vector<Case> cases()
{
    std::vector<Case> cs;
    // 2. Box minus a cylinder whose end faces lie in the box's top and bottom faces.
    cs.push_back({"2", "Difference: box - cylinder, end faces coplanar", 1000 - pi * 4 * 10, 1e-4,
                  [] {
                      auto a = box(0, 0, 0, 10, 10, 10);
                      auto b = cylinder(ON_Plane(P(5, 5, 0), ON_3dVector::ZAxis), 2, 10);
                      return dnBool2(*a, *b, dn::BooleanOp::Difference);
                  },
                  [] {
                      auto a = box(0, 0, 0, 10, 10, 10);
                      auto b = cylinder(ON_Plane(P(5, 5, 0), ON_3dVector::ZAxis), 2, 10);
                      return occtBoolean(*a, *b, Op::Cut);
                  }});
    // 3. Two cylinders touching along a line (side by side).
    cs.push_back({"3", "Union: two cylinders touching along a line", 2 * pi * 4 * 10, 1e-4,
                  [] {
                      auto a = cylinder(ON_Plane(P(0, 0, 0), ON_3dVector::ZAxis), 2, 10);
                      auto b = cylinder(ON_Plane(P(4, 0, 0), ON_3dVector::ZAxis), 2, 10);
                      return dnBool2(*a, *b, dn::BooleanOp::Union);
                  },
                  [] {
                      auto a = cylinder(ON_Plane(P(0, 0, 0), ON_3dVector::ZAxis), 2, 10);
                      auto b = cylinder(ON_Plane(P(4, 0, 0), ON_3dVector::ZAxis), 2, 10);
                      return occtBoolean(*a, *b, Op::Fuse);
                  }});
    // 3b. A cylinder inside a box touching one side face along a line, sticking out of the top.
    cs.push_back({"3b", "Union: box + cylinder tangent to a side face inside", 1000 + pi * 4 * 5, 1e-4,
                  [] {
                      auto a = box(0, 0, 0, 10, 10, 10);
                      auto b = cylinder(ON_Plane(P(2, 5, 0), ON_3dVector::ZAxis), 2, 15);
                      return dnBool2(*a, *b, dn::BooleanOp::Union);
                  },
                  [] {
                      auto a = box(0, 0, 0, 10, 10, 10);
                      auto b = cylinder(ON_Plane(P(2, 5, 0), ON_3dVector::ZAxis), 2, 15);
                      return occtBoolean(*a, *b, Op::Fuse);
                  }});
    // 3c. Two cylinders of the same radius crossing at right angles (the meeting curves touch at two points).
    cs.push_back({"3c", "Union: equal cylinders crossing at right angles", 2 * pi * 4 * 12 - 16.0 * 8 / 3, 1e-4,
                  [] {
                      auto a = cylinder(ON_Plane(P(-6, 0, 0), ON_3dVector::XAxis), 2, 12);
                      auto b = cylinder(ON_Plane(P(0, -6, 0), ON_3dVector::YAxis), 2, 12);
                      return dnBool2(*a, *b, dn::BooleanOp::Union);
                  },
                  [] {
                      auto a = cylinder(ON_Plane(P(-6, 0, 0), ON_3dVector::XAxis), 2, 12);
                      auto b = cylinder(ON_Plane(P(0, -6, 0), ON_3dVector::YAxis), 2, 12);
                      return occtBoolean(*a, *b, Op::Fuse);
                  }});
    // 3d. Two boxes overlapping with their top and bottom faces in the same planes.
    cs.push_back({"3d", "Union: two boxes, top and bottom faces coplanar", 1300, 1e-6,
                  [] {
                      auto a = box(0, 0, 0, 10, 10, 10);
                      auto b = box(5, 2, 0, 15, 8, 10);
                      return dnBool2(*a, *b, dn::BooleanOp::Union);
                  },
                  [] {
                      auto a = box(0, 0, 0, 10, 10, 10);
                      auto b = box(5, 2, 0, 15, 8, 10);
                      return occtBoolean(*a, *b, Op::Fuse);
                  }});
    // 4. Fifty spheres placed at random (fixed seed).
    static std::vector<std::pair<ON_3dPoint, double>> balls;
    if (balls.empty()) {
        std::mt19937 rng(15);
        std::uniform_real_distribution<double> pos(0, 20), rad(1.5, 3.5);
        for (int i = 0; i < 50; ++i) {
            const double x = pos(rng), y = pos(rng), z = pos(rng), r = rad(rng);
            balls.push_back({P(x, y, z), r});
        }
    }
    cs.push_back({"4", "Union: 50 random spheres", sphereUnionVolume(balls, -4, 24), 3e-3,
                  [] {
                      std::vector<std::unique_ptr<ON_Brep>> bs;
                      std::vector<const ON_Brep*> ptrs;
                      for (const auto& [c, r] : balls) {
                          bs.push_back(sphere(r, c));
                          ptrs.push_back(bs.back().get());
                      }
                      const double t0 = now();
                      dn::BooleanResult res = dn::booleanSets(ptrs, {}, dn::BooleanOp::Union, kTol);
                      return dnBoolean(res, now() - t0);
                  },
                  [] {
                      return occtRun([] {
                          TopTools_ListOfShape args, tools;
                          bool first = true;
                          for (const auto& [c, r] : balls) {
                              auto b = sphere(r, c);
                              (first ? args : tools).Append(conv(*b));
                              first = false;
                          }
                          const double t0 = now();
                          BRepAlgoAPI_Fuse f;
                          f.SetArguments(args);
                          f.SetTools(tools);
                          f.Build();
                          TopoDS_Shape r;
                          if (f.IsDone()) {
                              f.SimplifyResult();
                              r = f.Shape();
                          }
                          return occtResult(r, now() - t0);
                      });
                  }});
    // 5. Box corner: the three edges at one vertex, radius 2.
    const double r5 = 2, l = 10;
    cs.push_back({"5", "FilletEdge: three edges at a box corner, r=2",
                  l * l * l - 3 * (1 - pi / 4) * r5 * r5 * (l - r5) - (r5 * r5 * r5 - pi * r5 * r5 * r5 / 6), 1e-4,
                  [] {
                      auto b = box(0, 0, 0, 10, 10, 10);
                      const auto e = edgesAt(*b, P(10, 10, 10));
                      const double t0 = now();
                      auto r = dn::filletEdges(*b, e, 2, kTol);
                      return dnFillet(r, now() - t0, e.size());
                  },
                  [] {
                      auto b = box(0, 0, 0, 10, 10, 10);
                      return occtFillet(*b, edgesAt(*b, P(10, 10, 10)), 2, 2);
                  }});
    // 6. The top edges of an extruded rounded rectangle (lines and arcs meeting tangentially), radius 1.
    {
        // Removed: the corner's cross-section (1 - pi/4) r^2 swept along the path of its centroid.
        const double r = 1, R = 3, area = 200 - (4 - pi) * R * R;
        const double c = r * (5.0 / 6 - pi / 4) / (1 - pi / 4);
        const double path = 2 * (20 - 2 * R) + 2 * (10 - 2 * R) + 2 * pi * (R - c);
        cs.push_back({"6", "FilletEdge: tangent chain (top of extruded rounded rectangle), r=1",
                      area * 5 - (1 - pi / 4) * r * r * path, 1e-4,
                      [] {
                          auto b = roundedSlab();
                          const auto e = edgesWhere(*b, [](const ON_3dPoint& p) { return std::abs(p.z - 5) < 1e-6; });
                          const double t0 = now();
                          auto res = dn::filletEdges(*b, e, 1, kTol);
                          return dnFillet(res, now() - t0, e.size());
                      },
                      [] {
                          auto b = roundedSlab();
                          return occtFillet(*b, edgesWhere(*b, [](const ON_3dPoint& p) { return std::abs(p.z - 5) < 1e-6; }), 1, 1);
                      }});
    }
    // 7. Variable radius, 1 to 2 along one box edge. (Volume: the round's section integrated along the edge, about.)
    cs.push_back({"7", "FilletEdge, variable radius 1 to 2 on one edge", 1000 - (1 - pi / 4) * 10 * (1 + 2 + 4) / 3.0, 5e-3,
                  [] {
                      Outcome o;
                      o.note = "not offered (one radius per command, docs/commands/fillet_edge.md)";
                      return o;
                  },
                  [] {
                      auto b = box(0, 0, 0, 10, 10, 10);
                      const auto e = edgesWhere(*b, [](const ON_3dPoint& p) { return std::abs(p.x - 10) < 1e-6 && std::abs(p.z - 10) < 1e-6; });
                      return occtFillet(*b, e, 1, 2);
                  }});
    // 8. Every edge of a box chamfered by 1.
    // (Each corner closed by a flat triangle: 3/4 of the corner cube cut by the chamfers and 1/12 more by the triangle.)
    cs.push_back({"8", "ChamferEdge: all 12 box edges, d=1", 1000 - 12 * 0.5 * 8 - 8 * (0.75 + 1.0 / 12), 1e-6,
                  [] {
                      auto b = box(0, 0, 0, 10, 10, 10);
                      std::vector<int> e;
                      for (int i = 0; i < b->m_E.Count(); ++i) e.push_back(i);
                      const double t0 = now();
                      auto r = dn::chamferEdges(*b, e, 1, kTol);
                      return dnFillet(r, now() - t0, e.size());
                  },
                  [] {
                      auto b = box(0, 0, 0, 10, 10, 10);
                      std::vector<int> e;
                      for (int i = 0; i < b->m_E.Count(); ++i) e.push_back(i);
                      return occtChamfer(*b, e, 1);
                  }});
    // 8b. Every edge of a box rounded, radius 1 (three rounds meet at every corner).
    cs.push_back({"8b", "FilletEdge: all 12 box edges, r=1",
                  512 + 6 * 64 + 3 * pi * 8 + 4.0 / 3 * pi, 1e-4,
                  [] {
                      auto b = box(0, 0, 0, 10, 10, 10);
                      std::vector<int> e;
                      for (int i = 0; i < b->m_E.Count(); ++i) e.push_back(i);
                      const double t0 = now();
                      auto r = dn::filletEdges(*b, e, 1, kTol);
                      return dnFillet(r, now() - t0, e.size());
                  },
                  [] {
                      auto b = box(0, 0, 0, 10, 10, 10);
                      std::vector<int> e;
                      for (int i = 0; i < b->m_E.Count(); ++i) e.push_back(i);
                      return occtFillet(*b, e, 1, 1);
                  }});
    // 8c. The rim of a hole through a plate (a circle where a plane meets a cylinder), radius 0.5.
    {
        const double r = 0.5, R = 2;
        const double c = r * (5.0 / 6 - pi / 4) / (1 - pi / 4);
        cs.push_back({"8c", "FilletEdge: rim of a hole in a plate, r=0.5",
                      400 - pi * R * R * 2 - (1 - pi / 4) * r * r * 2 * pi * (R + c), 1e-4,
                      [] {
                          auto b = plateWithHole();
                          const auto e = edgesWhere(*b, [](const ON_3dPoint& p) {
                              return std::abs(p.z - 2) < 1e-6 && std::abs(p.DistanceTo(P(10, 5, 2)) - 2) < 1e-4;
                          });
                          const double t0 = now();
                          auto res = dn::filletEdges(*b, e, 0.5, kTol);
                          return dnFillet(res, now() - t0, e.size());
                      },
                      [] {
                          auto b = plateWithHole();
                          const auto e = edgesWhere(*b, [](const ON_3dPoint& p) {
                              return std::abs(p.z - 2) < 1e-6 && std::abs(p.DistanceTo(P(10, 5, 2)) - 2) < 1e-4;
                          });
                          return occtFillet(*b, e, 0.5, 0.5);
                      }});
    }
    // 9. Box without its top, walls 1 thick.
    cs.push_back({"9", "Shell: box, top removed, thickness 1", 1000 - 8 * 8 * 9, 1e-6,
                  [] {
                      auto b = box(0, 0, 0, 10, 10, 10);
                      const double t0 = now();
                      dn::MoveFacesResult r = dn::shellSolid(*b, {topFace(*b)}, 1, kTol);
                      Outcome o;
                      if (r.brep) o = ofBreps({r.brep.get()});
                      o.ms = now() - t0;
                      if (!r.brep) o.note = r.why;
                      return o;
                  },
                  [] {
                      auto b = box(0, 0, 0, 10, 10, 10);
                      return occtShell(*b, {topFace(*b)}, 1);
                  }});
    // 9b. A cylinder without its top, walls 1 thick (curved faces).
    cs.push_back({"9b", "Shell: cylinder r=5 h=10, top removed, thickness 1", pi * 25 * 10 - pi * 16 * 9, 1e-4,
                  [] {
                      auto b = cylinder(ON_Plane(P(0, 0, 0), ON_3dVector::ZAxis), 5, 10);
                      const double t0 = now();
                      dn::MoveFacesResult r = dn::shellSolid(*b, {topFace(*b)}, 1, kTol);
                      Outcome o;
                      if (r.brep) o = ofBreps({r.brep.get()});
                      o.ms = now() - t0;
                      if (!r.brep) o.note = r.why;
                      return o;
                  },
                  [] {
                      auto b = cylinder(ON_Plane(P(0, 0, 0), ON_3dVector::ZAxis), 5, 10);
                      return occtShell(*b, {topFace(*b)}, 1);
                  }});
    // 9c. Shell after rounding: the rounded slab of row 6 with its top rounded, hollowed from below.
    cs.push_back({"9c", "Shell: slab of row 6 (filleted top), bottom removed, thickness 0.5", 0, 0,
                  [] {
                      auto b0 = roundedSlab();
                      const auto e = edgesWhere(*b0, [](const ON_3dPoint& p) { return std::abs(p.z - 5) < 1e-6; });
                      auto f = dn::filletEdges(*b0, e, 1, kTol);
                      Outcome o;
                      if (!f.brep || !f.failed.empty()) {
                          o.note = "the fillet of row 6 failed first";
                          return o;
                      }
                      int bottom = -1;
                      for (int i = 0; i < f.brep->m_F.Count(); ++i) {
                          const ON_BrepFace& fc = f.brep->m_F[i];
                          if (std::abs(fc.PointAt(fc.Domain(0).Mid(), fc.Domain(1).Mid()).z) < 1e-6) bottom = i;
                      }
                      const double t0 = now();
                      dn::MoveFacesResult r = dn::shellSolid(*f.brep, {bottom}, 0.5, kTol);
                      if (r.brep) o = ofBreps({r.brep.get()});
                      o.ms = now() - t0;
                      if (!r.brep) o.note = r.why;
                      return o;
                  },
                  [] {
                      // OCCT rounds and shells it (both in OCCT, the way Kernel=OCCT would).
                      return occtRun([] {
                          auto b0 = roundedSlab();
                          const auto e = edgesWhere(*b0, [](const ON_3dPoint& p) { return std::abs(p.z - 5) < 1e-6; });
                          std::vector<TopoDS_Edge> E;
                          const TopoDS_Shape s = conv(*b0, &E);
                          BRepFilletAPI_MakeFillet mf(s);
                          for (int i : e) mf.Add(1, E[size_t(i)]);
                          mf.Build();
                          Outcome o;
                          if (!mf.IsDone()) {
                              o.note = "the fillet of row 6 failed first";
                              return o;
                          }
                          std::string why;
                          auto back = dn::occt::toBreps(mf.Shape(), why);
                          if (back.size() != 1) {
                              o.note = "fillet result not brought back: " + why;
                              return o;
                          }
                          int bottom = -1;
                          for (int i = 0; i < back[0]->m_F.Count(); ++i) {
                              const ON_BrepFace& fc = back[0]->m_F[i];
                              if (std::abs(fc.PointAt(fc.Domain(0).Mid(), fc.Domain(1).Mid()).z) < 1e-6) bottom = i;
                          }
                          return occtShell(*back[0], {bottom}, 0.5);
                      });
                  }});
    // OCCT on its own primitives, for the cases that are made of them.
    auto setNative = [&](const std::string& row, std::function<Outcome()> f) {
        for (auto& c : cs)
            if (c.row == row) c.native = std::move(f);
    };
    setNative("2", [] { return nBool(nBox(0, 0, 0, 10, 10, 10), nCyl(P(5, 5, 0), ON_3dVector::ZAxis, 2, 10), Op::Cut); });
    setNative("3", [] { return nBool(nCyl(P(0, 0, 0), ON_3dVector::ZAxis, 2, 10), nCyl(P(4, 0, 0), ON_3dVector::ZAxis, 2, 10), Op::Fuse); });
    setNative("3b", [] { return nBool(nBox(0, 0, 0, 10, 10, 10), nCyl(P(2, 5, 0), ON_3dVector::ZAxis, 2, 15), Op::Fuse); });
    setNative("3c", [] { return nBool(nCyl(P(-6, 0, 0), ON_3dVector::XAxis, 2, 12), nCyl(P(0, -6, 0), ON_3dVector::YAxis, 2, 12), Op::Fuse); });
    setNative("3d", [] { return nBool(nBox(0, 0, 0, 10, 10, 10), nBox(5, 2, 0, 15, 8, 10), Op::Fuse); });
    setNative("4", [] {
        return occtRun([] {
            TopTools_ListOfShape args, tools;
            bool first = true;
            for (const auto& [c, r] : balls) {
                (first ? args : tools).Append(nSphere(c, r));
                first = false;
            }
            const double t0 = now();
            BRepAlgoAPI_Fuse f;
            f.SetArguments(args);
            f.SetTools(tools);
            f.Build();
            TopoDS_Shape r;
            if (f.IsDone()) f.SimplifyResult(), r = f.Shape();
            return occtResult(r, now() - t0);
        });
    });
    setNative("5", [] {
        const TopoDS_Shape b = nBox(0, 0, 0, 10, 10, 10);
        std::vector<TopoDS_Edge> es;
        for (const auto& e : nEdges(b, [](const ON_3dPoint&) { return true; })) {
            const gp_Pnt a = BRep_Tool::Pnt(TopExp::FirstVertex(e)), z = BRep_Tool::Pnt(TopExp::LastVertex(e));
            if (a.Distance(gp_Pnt(10, 10, 10)) < 1e-6 || z.Distance(gp_Pnt(10, 10, 10)) < 1e-6) es.push_back(e);
        }
        return nFillet(b, es, 2);
    });
    setNative("8b", [] {
        const TopoDS_Shape b = nBox(0, 0, 0, 10, 10, 10);
        return nFillet(b, nEdges(b, [](const ON_3dPoint&) { return true; }), 1);
    });
    setNative("9", [] { return nShell(nBox(0, 0, 0, 10, 10, 10), 1); });
    setNative("9b", [] { return nShell(nCyl(P(0, 0, 0), ON_3dVector::ZAxis, 5, 10), 1); });
    return cs;
}

std::string cell(const Outcome& o, const Case& c)
{
    if (!o.ran && o.note.empty()) return "failed";
    if (!o.ran) {
        std::string s = "failed: " + o.note;
        for (char& ch : s)
            if (ch == '\n' || ch == '\t' || ch == '|') ch = ' ';
        return s;
    }
    char buf[256];
    const bool right = c.expected > 0 ? std::abs(o.volume - c.expected) <= c.volTol * c.expected : true;
    std::snprintf(buf, sizeof buf, "%s; %s%s; %d F / %d E; V %.3f%s; %.0f ms", o.solid ? "closed solid" : "**not a valid closed solid**",
                  o.pieces == 1 ? "1 piece" : (std::to_string(o.pieces) + " pieces").c_str(), "", o.faces, o.edges, o.volume,
                  c.expected > 0 ? (right ? " (right)" : " (**wrong**)") : "", o.ms);
    std::string s = buf;
    if (!o.note.empty()) s += "; " + o.note;
    for (char& ch : s)
        if (ch == '\n' || ch == '\t' || ch == '|') ch = ' ';
    return s;
}

}  // namespace

int main(int argc, char** argv)
{
    dn::initOpenNurbs();
    const std::string only = argc > 1 ? argv[1] : "";
    std::printf("| # | Case | Right volume | DNURBS now | OCCT 7.9.3 (same breps, converted) | OCCT on its own primitives |\n"
                "|---|---|---|---|---|---|\n");
    for (const Case& c : cases()) {
        if (!only.empty() && c.row != only && c.name.find(only) == std::string::npos) continue;
        const Outcome d = c.dnurbs();
        const Outcome o = c.occt();
        char ev[64];
        if (c.expected > 0)
            std::snprintf(ev, sizeof ev, "%.3f", c.expected);
        else
            std::snprintf(ev, sizeof ev, "-");
        const std::string n = c.native ? cell(c.native(), c) : "-";
        std::printf("| %s | %s | %s | %s | %s | %s |\n", c.row.c_str(), c.name.c_str(), ev, cell(d, c).c_str(), cell(o, c).c_str(),
                    n.c_str());
        std::fflush(stdout);
    }
    return 0;
}
