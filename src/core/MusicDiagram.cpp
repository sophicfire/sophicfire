// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64D: a score as a four-step sheet in the diagram grammar (see MusicDiagram.h).
#include "core/MusicDiagram.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/MusicAnalysis.h"
#include "core/MusicMap.h"

namespace dn::music {

namespace {

namespace mm = dn::music::map;

std::shared_ptr<const ON_Geometry> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    ON_Brep* b = ON_BrepBox(c);
    return std::shared_ptr<const ON_Geometry>(b);
}

std::shared_ptr<const ON_Geometry> line(double x0, double y0, double x1, double y1)
{
    return std::make_shared<ON_LineCurve>(ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y1, 0));
}

DiagramObject object(std::shared_ptr<const ON_Geometry> g, const std::string& role)
{
    DiagramObject o;
    o.geometry = std::move(g);
    o.role = role;
    return o;
}

// The same objects as the step before's surroundings (faint), for the next tile.
std::vector<DiagramObject> asContext(const std::vector<DiagramObject>& objs)
{
    std::vector<DiagramObject> out;
    for (const DiagramObject& o : objs)
        if (o.role == "operated" || o.role.empty()) out.push_back(object(o.geometry, "context"));
    return out;
}

std::string fmt(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", v);
    return b;
}

}  // namespace

bool spaceSheet(const Score& s, SpaceSheet& out, std::string& why, const SpaceSheetSpec& spec)
{
    out = {};
    if (s.bars.empty() || s.noteCount() == 0) return why = "the score has no notes to draw", false;
    if (!(spec.beat > 0) || !(spec.semitone > 0) || !(spec.depth > 0) || !(spec.maxHeight > spec.minHeight) || !(spec.minHeight > 0))
        return why = "the sheet's sizes are not positive", false;
    int lo = 127, hi = 0;
    for (const Event& e : s.events)
        if (!e.rest()) lo = std::min(lo, e.pitch), hi = std::max(hi, e.pitch);
    const double B = spec.beat, P = spec.semitone, D = spec.depth;
    const double rollDepth = (hi - lo + 1) * P;
    const double length = s.length * B;

    // ---- 1 SCORE: each note a thin slab (time along x, pitch along y), bar lines as guides.
    DiagramStep score;
    score.title = "SCORE  乐谱";
    int drawn = 0;
    for (const Event& e : s.events) {
        if (e.rest()) continue;
        if (drawn == spec.maxNotes) {
            out.notes.push_back("the score tile draws the first " + std::to_string(spec.maxNotes) + " of " + std::to_string(s.noteCount()) + " notes");
            break;
        }
        const double x0 = e.start * B, x1 = (e.start + e.duration) * B - std::min(0.12, 0.2 * e.duration * B);
        const double y0 = (e.pitch - lo) * P;
        score.objects.push_back(object(box(x0, y0, 0, std::max(x1, x0 + 0.05), y0 + 0.8 * P, 0.4), ""));
        ++drawn;
    }
    for (const Bar& b : s.bars) score.objects.push_back(object(line(b.start * B, -0.4, b.start * B, rollDepth + 0.4), "guide"));
    score.objects.push_back(object(line(length, -0.4, length, rollDepth + 0.4), "guide"));
    std::string meters;
    for (const TimeChange& t : s.times) meters += (meters.empty() ? "" : " ") + std::to_string(t.numerator) + "/" + std::to_string(t.denominator);
    if (meters.empty() && !s.bars.empty()) meters = std::to_string(s.bars.front().numerator) + "/" + std::to_string(s.bars.front().denominator);
    score.caption = std::to_string(s.bars.size()) + " 小节 " + std::to_string(s.noteCount()) + " 个音：横向时间，纵向音高";

    // ---- 2 RHYTHM: a post on each big beat in front of the roll, as tall as its weight (3 strong, 2 medium, 1 weak).
    DiagramStep rhythm;
    rhythm.title = "RHYTHM  节奏";
    rhythm.objects = asContext(score.objects);
    int posts = 0;
    for (const Bar& b : s.bars) {
        const Meter m = meterOf(b.numerator, b.denominator);
        for (size_t i = 0; i < m.beats.size(); ++i) {
            // A pickup bar counts from its end: only the big beats that fall inside it.
            const double at = b.length < m.length() - 1e-9 ? m.beats[i] - (m.length() - b.length) : m.beats[i];
            if (at < -1e-9 || at >= b.length - 1e-9) continue;
            const double x = (b.start + at) * B, w = 0.5;
            const double h = 0.9 + 1.1 * (i < m.weights.size() ? m.weights[i] : 1);
            rhythm.objects.push_back(object(box(x, -1.6, 0, x + w, -1.6 + w, h), "operated"));
            ++posts;
        }
    }
    rhythm.caption = meters + "：每个大拍一根杆，强拍最高";

    // ---- 3 GRID: bays as Bars to Bays (music.map_bays) lays them out, a column at each bay line, two rows.
    std::vector<mm::BarIn> barsIn;
    for (const Bar& b : s.bars) barsIn.push_back({b.start, b.length, b.numerator, b.denominator});
    mm::BaySpec bs;
    bs.group = mm::BayGroup::Pulse;
    bs.beatLength = B;
    bs.downbeat = spec.downbeat;
    bs.secondary = spec.secondary;
    const std::vector<mm::Bay> bays = mm::bays(barsIn, bs);
    out.bays = int(bays.size());
    DiagramStep grid;
    grid.title = "GRID  网格";
    for (const DiagramObject& o : rhythm.objects)
        if (o.role == "operated") grid.objects.push_back(object(o.geometry, "context"));
    std::vector<double> lines;
    for (const mm::Bay& b : bays) lines.push_back(b.x0);
    if (!bays.empty()) lines.push_back(bays.back().x1);
    for (size_t i = 0; i < lines.size(); ++i) {
        const bool barLine = i == 0 || i + 1 == lines.size() || bays[i].inBar == 0;
        const double c = barLine ? 0.6 : 0.4, h = 4;
        for (double y : {0.0, D - c}) grid.objects.push_back(object(box(lines[i] - c / 2, y, 0, lines[i] + c / 2, y + c, h), "operated"));
    }
    grid.caption = std::to_string(bays.size()) + " 个开间：强拍开间宽 " + fmt(spec.downbeat) + " 倍";

    // ---- 4 MASS: a block a bay, as tall as the mean pitch sounding in it (weighted by how long each note sounds there),
    // mapped linearly from the lowest bay's to the highest bay's (Pitch to Size's map, over the bays rather than the notes:
    // a texture whose top note hardly moves still shows its harmony rising and falling). A silent bay is half the lowest.
    DiagramStep mass;
    mass.title = "MASS  体量";
    for (const DiagramObject& o : grid.objects)
        if (o.role == "operated") mass.objects.push_back(object(o.geometry, "context"));
    std::vector<double> mean(bays.size(), -1);
    double meanLo = 1e300, meanHi = -1e300;
    for (size_t i = 0; i < bays.size(); ++i) {
        const mm::Bay& b = bays[i];
        double sum = 0, weight = 0;
        for (const Event& e : s.events) {
            if (e.rest()) continue;
            const double overlap = std::min(e.start + e.duration, b.start + b.length) - std::max(e.start, b.start);
            if (overlap > 1e-9) sum += overlap * e.pitch, weight += overlap;
        }
        if (weight > 0) mean[i] = sum / weight, meanLo = std::min(meanLo, mean[i]), meanHi = std::max(meanHi, mean[i]);
    }
    for (size_t i = 0; i < bays.size(); ++i) {
        const mm::Bay& b = bays[i];
        const double h = mean[i] < 0 ? spec.minHeight * 0.5 : mm::mapRange(mean[i], meanLo, meanHi, spec.minHeight, spec.maxHeight);
        const double inset = 0.05 * (b.x1 - b.x0);
        mass.objects.push_back(object(box(b.x0 + inset, 0.3, 0, b.x1 - inset, D - 0.3, h), "operated"));
    }
    const Structure st = analyse(s);
    mass.caption = "每开间一块，高跟平均音高；曲式 " + (st.form.letters.empty() ? std::string("-") : st.form.letters);

    out.steps = {std::move(score), std::move(rhythm), std::move(grid), std::move(mass)};
    for (size_t i = 0; i < out.steps.size(); ++i) out.steps[i].number = int(i) + 1;
    out.methods = {"read_music op=summary; music.read", "music.bars (Accents: big_beat, accent)", "music.map_bays (Group=pulse, Downbeat, Secondary)",
                   "music.map_pitch or music.map_form (Masses into arch.building)"};
    (void)posts;
    return true;
}

DiagramRequest spaceSheetRequest(const SpaceSheet& sheet, const DiagramStyle* style)
{
    DiagramRequest rq;
    rq.steps = sheet.steps;
    rq.style = style;
    rq.columns = 4;
    rq.metersPerUnit = 1;
    rq.view.kind = DiagramViewKind::Axon;
    return rq;
}

bool keptScore(const Document& doc, const std::string& name, Score& out, std::string& why)
{
    const std::vector<std::string> names = scoreNames(doc);
    std::string list;
    for (const std::string& n : names) list += (list.empty() ? "" : ", ") + n;
    std::string which = name;
    if (which.empty()) {
        if (names.empty()) return why = "no score is kept in the model: read_music op=read path= (or ReadMusic) reads one in", false;
        if (names.size() > 1) return why = "several scores are kept: give name= (" + list + ")", false;
        which = names.front();
    }
    if (!findScore(doc, which, out)) return why = "no score \"" + which + "\" in the model" + (list.empty() ? std::string() : " (kept: " + list + ")"), false;
    return true;
}

}  // namespace dn::music
