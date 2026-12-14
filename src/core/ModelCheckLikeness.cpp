// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card LIKE (docs/commands/likeness.md): check checks=["likeness"]: core/Likeness.h's measuring as rows, each pass /
// warn / fail, and a first row that names the biggest differences, biggest first (what a person drawing fixes first).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Likeness.h"
#include "core/ModelCheck.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[48];
    const double a = std::abs(v);
    std::snprintf(b, sizeof b, a >= 100 ? "%.0f" : "%.3g", std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}
std::string pct(double share)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.1f %%", 100 * share);
    return b;
}
std::string worst(const std::string& a, const std::string& b)
{
    auto rank = [](const std::string& l) { return l == "fail" ? 2 : l == "warn" ? 1 : 0; };
    return rank(a) >= rank(b) ? a : b;
}
Info feats(const std::vector<CurvatureFeature>& v)
{
    Info l = Info::listOf({});
    for (const auto& f : v) {
        Info m = Info::mapOf();
        m.set("at", Info::of(f.at));
        m.set("value", Info::of(f.value));
        l.list.push_back(std::move(m));
    }
    return l;
}
Info qualityInfo(const LineQuality& q)
{
    Info m = Info::mapOf();
    m.set("length", Info::of(q.length));
    m.set("evenness", Info::of(q.evenness));
    m.set("inflections", Info::of(q.inflections));
    m.set("kinks", feats(q.kinks));
    m.set("wobbles", feats(q.wobbles));
    m.set("flat_spots", feats(q.flats));
    m.set("bends_most_at", feats(q.peaks));
    m.set("verdict", Info::of(q.verdict));
    return m;
}

struct Diff {
    double size;  // a share of the object's size, comparable across kinds
    std::string text;
};

std::string gapText(const LikenessView& V, const LikenessGap& g, bool tall = false)
{
    const bool alongU = g.edge == "top" || g.edge == "bottom";
    // card CAGEFIX (1): a tall subject (length_axis z): the left and right outlines are its sides along the height, the
    // upper and lower ones its ends across the width
    std::string where = alongU ? std::string("its ") + (g.edge == "top" ? "upper" : "lower") + (tall ? " end" : " outline") + " from " + num(100 * g.fromShare) + " to " +
                                     num(100 * g.toShare) + " % of the " + (tall ? "width" : "length") + " (" + V.uWord + " " + num(g.from) + ".." + num(g.to) + ")"
                               : std::string("its ") + (g.edge == "start" ? "-" + V.uWord : "+" + V.uWord) + (tall ? " side" : " end") + " from " +
                                     num(100 * g.fromShare) + " to " + num(100 * g.toShare) + " % of the height";
    std::string what = g.over ? "ours reaches " + num(g.maxGap) + " beyond the reference" : "ours falls " + num(g.maxGap) + " short of the reference";
    if (alongU && g.edge == "top") what = g.over ? "ours is " + num(g.maxGap) + " too high" : "ours is " + num(g.maxGap) + " too low";
    if (alongU && g.edge == "bottom") what = g.over ? "ours hangs " + num(g.maxGap) + " too low" : "ours stops " + num(g.maxGap) + " too high";
    std::string t = V.name + ", " + where + ": " + what + " (" + pct(g.share) + ", most at " + (alongU ? V.uWord : V.vWord) + " " + num(g.at) + ")";
    if (!g.region.empty()) t += ", " + g.region;
    if (!g.hint.empty()) t += "; fix: " + g.hint;
    return t;
}

}  // namespace

std::vector<CheckRow> likenessChecks(const Document& doc, const CheckRequest& req, std::string& error)
{
    std::vector<CheckRow> out;
    LikenessRequest lr = req.likeness.value_or(LikenessRequest{});
    if (lr.ours.empty()) lr.ours = req.ids;
    if (lr.ref.empty()) lr.ref = req.against;
    const LikenessResult r = measureLikeness(doc, lr);
    if (req.likenessOut) *req.likenessOut = r;
    if (!r.why.empty()) {
        error = r.why;
        return out;
    }
    const LikenessLimits& lim = lr.limits;
    std::vector<Diff> diffs;
    auto add = [&](const std::string& item, const std::string& level, const std::string& summary, Info more) {
        CheckRow row;
        Info head = Info::mapOf();
        head.set("check", Info::of("likeness"));
        head.set("item", Info::of(item));
        head.set("level", Info::of(level));
        head.set("summary", Info::of(summary));
        if (more.kind == Info::Kind::Map)
            for (auto& kv : more.map) head.set(kv.first, std::move(kv.second));
        row.row = std::move(head);
        row.pass = level != "fail";
        row.failLine = "likeness " + item + ": " + summary;
        out.push_back(std::move(row));
    };
    std::string overall = "pass";
    std::vector<CheckRow> rows;
    // silhouettes
    for (const auto& V : r.views) {
        const bool tall = r.lengthAxis == 2 && V.vAxis == 2;  // card CAGEFIX (1)
        Info m = Info::mapOf();
        m.set("view", Info::of(V.name));
        if (!V.ok) {
            m.set("why", Info::of(V.why));
            add("silhouette", "warn", V.name + ": not measured: " + V.why, std::move(m));
            overall = worst(overall, "warn");
            continue;
        }
        m.set("reference", Info::of(V.refKind + (V.refPath.empty() ? "" : " " + V.refPath)));
        m.set("u", Info::of(V.uWord));
        m.set("v", Info::of(V.vWord));
        m.set("iou", Info::of(V.iou));
        m.set("over", Info::of(V.over));
        m.set("under", Info::of(V.under));
        if (V.mirrored) m.set("mirrored", Info::of(true));
        m.set("reference_extent", Info::listOf({Info::of(V.refU0), Info::of(V.refU1), Info::of(V.refV0), Info::of(V.refV1)}));
        m.set("ours_extent", Info::listOf({Info::of(V.oursU0), Info::of(V.oursU1), Info::of(V.oursV0), Info::of(V.oursV1)}));
        Info gl = Info::listOf({});
        double big = 0;
        for (const auto& g : V.gaps) {
            Info x = Info::mapOf();
            x.set("edge", Info::of(g.edge));
            x.set("over", Info::of(g.over));
            x.set("from_share", Info::of(g.fromShare));
            x.set("to_share", Info::of(g.toShare));
            x.set("max_gap", Info::of(g.maxGap));
            x.set("share", Info::of(g.share));
            x.set("at", Info::of(g.at));
            if (!g.region.empty()) x.set("region", Info::of(g.region));
            if (!g.hint.empty()) x.set("hint", Info::of(g.hint));
            x.set("text", Info::of(gapText(V, g, tall)));
            gl.list.push_back(std::move(x));
            big = std::max(big, g.share);
            diffs.push_back({g.share, gapText(V, g, tall)});
        }
        m.set("gaps", std::move(gl));
        const std::string lvIou = V.iou >= lim.iou ? "pass" : V.iou >= lim.iouWarn ? "warn" : "fail";
        const std::string lvGap = big <= lim.gap ? "pass" : big <= lim.gapWarn ? "warn" : "fail";
        const std::string level = worst(lvIou, lvGap);
        overall = worst(overall, level);
        diffs.push_back({(1 - V.iou) * 0.5, V.name + " outline overlaps " + num(V.iou) + " (ours outside " + pct(V.over) + " of the reference's area, missing " + pct(V.under) + ")"});
        std::string s = V.name + ": overlap " + num(V.iou) + " (ours outside " + pct(V.over) + " of the reference's area, missing " + pct(V.under) + ")";
        if (V.mirrored) s += ", ours mirrored";
        if (!V.gaps.empty()) s += "; largest gap: " + gapText(V, V.gaps.front(), tall);
        else s += "; no gap over " + pct(0.005);
        add("silhouette", level, s, std::move(m));
    }
    // landmarks
    if (!r.landmarks.empty()) {
        Info l = Info::listOf({});
        std::string level = "pass";
        int both = 0;
        for (const auto& d : r.landmarks) {
            Info x = Info::mapOf();
            x.set("name", Info::of(d.name));
            x.set("source", Info::of(d.source));
            if (!d.view.empty()) x.set("view", Info::of(d.view));
            if (d.hasOurs) x.set("ours", Info::of(d.ours));
            if (d.hasRef) x.set("reference", Info::of(d.ref));
            if (d.hasOurs && d.hasRef) {
                ++both;
                x.set("d_length", Info::of(d.dLength));
                x.set("d_width", Info::of(d.dWidth));
                x.set("d_height", Info::of(d.dHeight));
                x.set("worst", Info::of(d.worst));
                level = worst(level, d.worst <= lim.landmark ? "pass" : d.worst <= lim.landmarkWarn ? "warn" : "fail");
                diffs.push_back({d.worst, "landmark " + d.text});
            }
            x.set("text", Info::of(d.text));
            l.list.push_back(std::move(x));
        }
        Info m = Info::mapOf();
        m.set("landmarks", std::move(l));
        std::string s = std::to_string(both) + " landmark(s) on both";
        if (both && r.landmarks.front().hasOurs && r.landmarks.front().hasRef) s += "; the farthest: " + r.landmarks.front().text;
        overall = worst(overall, level);
        add("landmarks", level, s, std::move(m));
    }
    // lines
    for (const auto& L : r.lines) {
        Info m = Info::mapOf();
        m.set("line", Info::of(L.name));
        m.set("against", Info::of(L.refWhat));
        if (!L.ok) {
            m.set("why", Info::of(L.why));
            add("line", "warn", L.name + ": not measured: " + L.why, std::move(m));
            overall = worst(overall, "warn");
            continue;
        }
        m.set("ours", qualityInfo(L.ours));
        std::string level = L.ours.evenness >= lim.evenness ? "pass" : L.ours.evenness >= lim.evennessWarn ? "warn" : "fail";
        std::string s = L.name + ": " + L.ours.verdict + " (evenness " + num(L.ours.evenness) + ")";
        if (L.hasRef) {
            m.set("reference", qualityInfo(L.ref));
            m.set("mean_off", Info::of(L.meanOff));
            m.set("max_off", Info::of(L.maxOff));
            m.set("max_off_at", Info::of(L.maxOffAt));
            m.set("max_off_share", Info::of(L.offShare));
            Info st = Info::listOf({});
            for (const auto& x : L.stretches) {
                Info y = Info::mapOf();
                y.set("from", Info::of(x.from));
                y.set("to", Info::of(x.to));
                y.set("ours_is", Info::of(x.flatter ? "flatter" : "tighter"));
                y.set("curvature_ratio", Info::of(x.ratio));
                st.list.push_back(std::move(y));
            }
            m.set("stretches", std::move(st));
            // card CAGE5: each view's distance (both lines flattened into it)
            Info pv = Info::listOf({});
            for (const auto& v : L.perView) {
                Info y = Info::mapOf();
                y.set("view", Info::of(v.view));
                if (!v.ok) {
                    y.set("why", Info::of(v.why));
                } else {
                    y.set("mean_off", Info::of(v.meanOff));
                    y.set("max_off", Info::of(v.maxOff));
                    y.set("max_off_at", Info::of(v.maxOffAt));
                }
                pv.list.push_back(std::move(y));
            }
            m.set("per_view", std::move(pv));
            Info notes = Info::listOf({});
            for (const auto& n : L.notes) notes.list.push_back(Info::of(n));
            m.set("notes", std::move(notes));
            s += "; against " + L.refWhat + ": off by " + num(L.meanOff) + " on average, " + num(L.maxOff) + " at most (at " + num(100 * L.maxOffAt) + " % along)";
            for (const auto& v : L.perView)
                if (v.ok) s += "; " + v.view + " view: " + num(v.meanOff) + " mean, " + num(v.maxOff) + " max";
            if (!L.notes.empty()) s += "; " + L.notes.front();
            level = worst(level, L.offShare <= lim.gap ? "pass" : L.offShare <= lim.gapWarn ? "warn" : "fail");
            diffs.push_back({L.offShare, "line " + L.name + " off by up to " + num(L.maxOff) + " from " + L.refWhat});
        }
        diffs.push_back({(1 - L.ours.evenness) * 0.05, "line " + L.name + ": " + L.ours.verdict});
        overall = worst(overall, level);
        add("line", level, s, std::move(m));
    }
    // turns
    if (lr.turns) {
        Info m = Info::mapOf();
        Info rt = Info::listOf({});
        int off = 0;
        for (const auto& t : r.turnMatches) {
            Info x = Info::mapOf();
            x.set("name", Info::of(t.ref.name));
            x.set("kind", Info::of(t.ref.kind));
            x.set("status", Info::of(t.status));
            x.set("centre", Info::of(t.ref.centre));
            x.set("length", Info::of(t.ref.length));
            x.set("angle", Info::of(t.ref.angle));
            x.set("radius", Info::of(t.ref.radius));
            x.set("view", Info::of(t.ref.view));
            x.set("ours_angle", Info::of(t.oursAngle));
            x.set("ours_radius", Info::of(t.oursRadius));
            x.set("offset", Info::of(t.offset));
            x.set("ours_line", Info::of(t.oursLine));
            x.set("text", Info::of(t.text));
            rt.list.push_back(std::move(x));
            if (t.status != "matched") {
                ++off;
                diffs.push_back({t.severity * 0.06, "turn " + t.text});
            }
        }
        Info ex = Info::listOf({});
        for (const auto& t : r.extraTurns) {
            Info x = Info::mapOf();
            x.set("kind", Info::of(t.kind));
            x.set("centre", Info::of(t.centre));
            x.set("angle", Info::of(t.angle));
            x.set("radius", Info::of(t.radius));
            x.set("length", Info::of(t.length));
            ex.list.push_back(std::move(x));
            diffs.push_back({t.angle / 90 * 0.03, "ours turns " + num(t.angle) + " deg (r " + num(t.radius) + ") near (" + num(t.centre.x) + ", " +
                                                      num(t.centre.y) + ", " + num(t.centre.z) + ") where the reference does not"});
        }
        m.set("turns", std::move(rt));
        m.set("extra_turns", std::move(ex));
        // Card CAGE3: the time taken and what its limit left unmeasured
        m.set("seconds", Info::of(r.turnsSeconds));
        Info nm = Info::listOf({});
        for (const auto& t : r.turnsNotMeasured) nm.list.push_back(Info::of(t));
        m.set("not_measured", std::move(nm));
        if (r.smallPartsDropped) m.set("small_parts_left_out", Info::of(double(r.smallPartsDropped)));
        const int n = int(r.turnMatches.size());
        const std::string level = off == 0 && r.extraTurns.empty() ? "pass" : (off <= std::max(1, n / 4) && r.extraTurns.size() <= 1) ? "warn" : "fail";
        std::string s = std::to_string(n) + " turn(s) on the reference, " + std::to_string(off) + " off on ours";
        if (!r.extraTurns.empty()) s += ", " + std::to_string(r.extraTurns.size()) + " turn(s) ours has that it does not";
        for (const auto& t : r.turnMatches)
            if (t.status != "matched") {
                s += "; worst: " + t.text;
                break;
            }
        if (!r.turnsNotMeasured.empty())
            s += "; not measured (the " + num(lr.turnsSeconds) + " s time limit): " + std::to_string(r.turnsNotMeasured.size()) + " item(s), listed in not_measured";
        overall = worst(overall, level);
        add("turns", level, s, std::move(m));
    }
    // the first row: biggest first
    std::stable_sort(diffs.begin(), diffs.end(), [](const Diff& a, const Diff& b) { return a.size > b.size; });
    Info first = Info::listOf({});
    std::string s;
    for (size_t i = 0; i < diffs.size() && i < 5; ++i) {
        first.list.push_back(Info::of(diffs[i].text));
        if (i < 3) s += (s.empty() ? "" : " | ") + std::to_string(i + 1) + ") " + diffs[i].text;
    }
    Info m = Info::mapOf();
    m.set("fix_first", std::move(first));
    Info notes = Info::listOf({});
    for (const auto& n : r.notes) notes.list.push_back(Info::of(n));
    m.set("notes", std::move(notes));
    m.set("length_axis", Info::of(std::string(1, char('x' + r.lengthAxis))));
    m.set("reference_size", Info::listOf({Info::of(r.length), Info::of(r.width), Info::of(r.height)}));
    CheckRow head;
    {
        Info h = Info::mapOf();
        h.set("check", Info::of("likeness"));
        h.set("item", Info::of("summary"));
        h.set("level", Info::of(overall));
        h.set("summary", Info::of(diffs.empty() ? std::string("no difference found over the limits") : "fix the biggest first: " + s));
        for (auto& kv : m.map) h.set(kv.first, std::move(kv.second));
        head.row = std::move(h);
        head.pass = overall != "fail";
        head.failLine = "likeness: " + likenessSummary(r);
    }
    out.insert(out.begin(), std::move(head));
    return out;
}

}  // namespace dn
