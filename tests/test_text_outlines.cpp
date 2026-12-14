// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// TextObject's outlines from a system font (docs/commands/text_object.md, section 5).
#include <QApplication>
#include <QFontDatabase>
#include <cmath>
#include <cstdio>
#include <tuple>

#include "TextOutlines.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "core/TextObject.h"

namespace {
int checks = 0, failed = 0;
void check(bool ok, const char* what)
{
    ++checks;
    if (!ok) {
        ++failed;
        std::printf("  FAIL %s\n", what);
    }
}
ON_BoundingBox box(const std::vector<std::shared_ptr<const ON_Curve>>& cs)
{
    ON_BoundingBox b;
    for (const auto& c : cs) b.Union(c->BoundingBox());
    return b;
}
TextSettings settings(const QString& text)
{
    TextSettings s;
    s.text = text;
    s.family = QStringLiteral("Helvetica");
    s.height = 10;
    return s;
}
}  // namespace

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    // 1. "H": one closed outline, 10 high (a capital letter's height).
    {
        auto h = textOutlines(settings(QStringLiteral("H")));
        check(h.size() == 1 && h[0]->IsClosed(), "H is one closed outline");
        const ON_BoundingBox b = box(h);
        std::printf("  H: %zu outline(s), from y %.4f to %.4f\n", h.size(), b.m_min.y, b.m_max.y);
        check(std::abs(b.m_min.y) < 0.05 && std::abs(b.m_max.y - 10) < 0.05, "H stands on the baseline, 10 high");
        // Its outline turns only between segments: it explodes into the 12 straight sides, and a solid H has a flat
        // wall for each (12) and the two caps.
        const auto* pc = h.empty() ? nullptr : ON_PolyCurve::Cast(h[0].get());
        check(pc && pc->Count() == 12, "H's outline is 12 segments");
        dn::TextRequest r;
        r.loops = h;
        r.output = dn::TextOutput::Solids;
        r.thickness = 2;
        std::string why;
        auto g = dn::textGeometry(r, 0.001, why);
        const auto* hb = g.size() == 1 ? ON_Brep::Cast(g[0].get()) : nullptr;
        check(hb && hb->IsSolid() && hb->m_F.Count() == 14, "solid H: 12 walls and 2 caps");
    }
    // 2. "O": the outline and its hole.
    {
        auto o = textOutlines(settings(QStringLiteral("O")));
        check(o.size() == 2, "O has two outlines");
    }
    // 3. "AB 12" as surfaces: one per piece; A and B with holes; the space gives nothing.
    {
        TextSettings s = settings(QStringLiteral("AB 12"));
        dn::TextRequest r;
        for (auto& c : textOutlines(s)) r.loops.push_back(c);
        r.output = dn::TextOutput::Surfaces;
        std::string why;
        auto g = dn::textGeometry(r, 0.001, why);
        int holes = 0;
        for (const auto& x : g)
            if (const auto* b = ON_Brep::Cast(x.get())) holes += b->m_L.Count() - b->m_F.Count();
        std::printf("  AB 12: %zu surfaces, %d holes\n", g.size(), holes);
        check(g.size() == 4 && holes == 3, "AB 12: four surfaces, holes in A (1) and B (2)");
    }
    // 4. A Chinese character as solids, 2 thick: valid closed solids.
    {
        TextSettings s = settings(QString::fromUtf8("回"));
        s.family = QStringLiteral("PingFang SC");
        dn::TextRequest r;
        for (auto& c : textOutlines(s)) r.loops.push_back(c);
        r.output = dn::TextOutput::Solids;
        r.thickness = 2;
        std::string why;
        auto g = dn::textGeometry(r, 0.001, why);
        bool all = !g.empty();
        for (const auto& x : g) {
            const auto* b = ON_Brep::Cast(x.get());
            all = all && b && b->IsValid() && b->IsSolid() && std::abs(b->BoundingBox().m_max.z - 2) < 1e-9;
        }
        std::printf("  回: %zu outlines, %zu solids%s\n", r.loops.size(), g.size(), why.empty() ? "" : (" (" + why + ")").c_str());
        check(all, "回 as valid solids 2 thick");
    }
    // 5, 6. Two lines, centred: the second 16 lower; the first line's middle at the origin.
    {
        TextSettings s = settings(QStringLiteral("HH\nH"));
        s.align = TextSettings::Align::Center;
        auto o = textOutlines(s);
        check(o.size() == 3, "three H outlines");
        if (o.size() == 3) {
            const ON_BoundingBox first = box({o[0], o[1]}), second = o[2]->BoundingBox();
            check(std::abs((first.m_min.x + first.m_max.x) / 2) < 0.6, "first line centred on the origin");
            check(std::abs(second.m_min.y + 16) < 0.05, "second line 1.6 heights lower");
        }
    }
    // 8. Italic leans.
    {
        auto upright = box(textOutlines(settings(QStringLiteral("I"))));
        TextSettings s = settings(QStringLiteral("I"));
        s.italic = true;
        auto leaning = box(textOutlines(s));
        check(leaning.m_max.x - leaning.m_min.x > upright.m_max.x - upright.m_min.x + 0.5, "italic I leans (wider box)");
    }
    // The display meshes of text solids cover each face exactly: mesh area equal to the face's area (from its trims).
    {
        auto faceArea = [](const ON_BrepFace& f) {
            double a = 0;
            for (int li = 0; li < f.LoopCount(); ++li) {
                const ON_BrepLoop* l = f.Loop(li);
                std::vector<ON_2dPoint> poly;
                for (int ti = 0; ti < l->TrimCount(); ++ti) {
                    const ON_BrepTrim* t = l->Trim(ti);
                    for (int k = 0; k < 400; ++k) {
                        const ON_3dPoint q = t->PointAt(t->Domain().ParameterAt(k / 400.0));
                        poly.push_back(ON_2dPoint(q.x, q.y));
                    }
                }
                double la = 0;
                for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) la += poly[j].x * poly[i].y - poly[i].x * poly[j].y;
                a += la / 2;
            }
            return std::abs(a);  // in the surface's (u, v); for the flat faces here that is the area itself
        };
        int worstFace = 0;
        double worst = 0;
        for (const auto& [text, family] : {std::pair{QStringLiteral("DNURBS"), QStringLiteral("Helvetica")},
                                           std::pair{QString::fromUtf8("哈哈"), QStringLiteral("PingFang SC")}}) {
            TextSettings s = settings(text);
            s.family = family;
            dn::TextRequest r;
            for (auto& c : textOutlines(s)) r.loops.push_back(c);
            r.output = dn::TextOutput::Solids;
            r.thickness = 5;
            std::string why;
            for (const auto& g : dn::textGeometry(r, 0.001, why)) {
                const auto* b = ON_Brep::Cast(g.get());
                if (!b) continue;
                for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                    const ON_BrepFace& f = b->m_F[fi];
                    if (!f.IsPlanar()) continue;
                    ON_Plane pl;
                    f.IsPlanar(&pl);
                    if (std::abs(pl.zaxis.z) < 0.99) continue;  // the caps (top and bottom)
                    std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
                    const dn::DisplayMesh m = dn::meshBrep(*one, dn::displaySettings(*b));
                    double ma = 0;
                    auto tri = [&](int i, int j, int k) {
                        ma += ON_CrossProduct(m.vertices[size_t(j)] - m.vertices[size_t(i)], m.vertices[size_t(k)] - m.vertices[size_t(i)]).Length() / 2;
                    };
                    for (const auto& q : m.faces) {
                        tri(q[0], q[1], q[2]);
                        if (q[2] != q[3]) tri(q[0], q[2], q[3]);
                    }
                    // Surface (u, v) of these flat faces is in model units only if the plane's frame is unit: compare in
                    // proportion instead, against the mesh of the untrimmed... simpler: the outline polygon in space.
                    double fa = 0;
                    for (int li = 0; li < f.LoopCount(); ++li) {
                        const ON_BrepLoop* l = f.Loop(li);
                        std::vector<ON_3dPoint> poly;
                        for (int ti = 0; ti < l->TrimCount(); ++ti) {
                            const ON_BrepTrim* t = l->Trim(ti);
                            const ON_Surface* srf = f.SurfaceOf();
                            for (int k = 0; k < 400; ++k) {
                                const ON_3dPoint q = t->PointAt(t->Domain().ParameterAt(k / 400.0));
                                poly.push_back(srf->PointAt(q.x, q.y));
                            }
                        }
                        double la = 0;
                        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) la += poly[j].x * poly[i].y - poly[i].x * poly[j].y;
                        fa += (li == 0 ? 1 : -1) * std::abs(la / 2);
                    }
                    const double off = std::abs(ma - fa) / fa;
                    if (off > worst) worst = off, worstFace = fi;
                    if (off > 0.01) std::printf("  %s: face %d mesh area %.3f, face area %.3f\n", text.toUtf8().constData(), fi, ma, fa);
                }
            }
        }
        (void)faceArea;
        std::printf("  text caps: worst mesh area off by %.4f%% (face %d)\n", worst * 100, worstFace);
        check(worst < 0.01, "text caps meshed exactly (area within 1%)");
    }
    // 12. Written to a file: "DNURBS" as curves, "回" as surfaces, "Ag" as solids 2 thick, side by side.
    if (const char* file = std::getenv("DNURBS_TEXT_3DM")) {
        dn::Document doc;
        auto add = [&](const QString& text, const QString& family, dn::TextOutput out, double x, double y = 0) {
            TextSettings s = settings(text);
            s.family = family;
            dn::TextRequest r;
            for (auto& c : textOutlines(s)) r.loops.push_back(c);
            r.output = out;
            r.thickness = 2;
            std::string why;
            for (auto& g : dn::textGeometry(r, 0.001, why)) {
                g->Translate(ON_3dVector(x, y, 0));
                doc.add(*g);
            }
        };
        add(QStringLiteral("DNURBS"), QStringLiteral("Helvetica"), dn::TextOutput::Curves, 0);
        add(QString::fromUtf8("回"), QStringLiteral("PingFang SC"), dn::TextOutput::Surfaces, 70);
        add(QStringLiteral("Ag"), QStringLiteral("Helvetica"), dn::TextOutput::Solids, 90);
        add(QStringLiteral("DNURBS"), QStringLiteral("Helvetica"), dn::TextOutput::Solids, 0, 25);
        add(QString::fromUtf8("哈哈"), QStringLiteral("PingFang SC"), dn::TextOutput::Solids, 70, 25);
        check(dn::write3dm(doc, file), "file written");
        std::printf("  file: %zu objects\n", doc.objects().size());
    }
    // Only solids (to look at their shading close up).
    if (const char* file = std::getenv("DNURBS_TEXT_SOLIDS_3DM")) {
        dn::Document doc;
        for (const auto& [text, family, x] : {std::tuple{QStringLiteral("DNURBS"), QStringLiteral("Helvetica"), 0.0},
                                              std::tuple{QString::fromUtf8("哈哈"), QStringLiteral("PingFang SC"), 70.0}}) {
            TextSettings s = settings(text);
            s.family = family;
            dn::TextRequest r;
            for (auto& c : textOutlines(s)) r.loops.push_back(c);
            r.output = dn::TextOutput::Solids;
            r.thickness = 5;
            std::string why;
            for (auto& g : dn::textGeometry(r, 0.001, why)) {
                g->Translate(ON_3dVector(x, 0, 0));
                doc.add(*g);
            }
        }
        check(dn::write3dm(doc, file), "solids file written");
    }
    std::printf("%s text_outlines (%d checks, %d failed)\n", failed ? "FAIL" : "PASS", checks, failed);
    return failed ? 1 : 0;
}
