// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Annotation.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace dn {

namespace {

ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return std::string(s.Array() ? s.Array() : "", size_t(s.Length()));
}

std::vector<std::string> linesOf(const std::string& text)
{
    std::vector<std::string> out;
    std::stringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
    }
    if (out.empty()) out.push_back({});
    return out;
}

// Line breaks as '\n', no trailing ones, '\r' gone.
std::string tidy(std::string text)
{
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
    return text;
}

bool blank(const std::string& text) { return text.find_first_not_of(" \t\r\n") == std::string::npos; }

// The words a text or leader keeps, lines separated by '\n' (openNURBS may keep '\r' or "\r\n").
std::string plain(const ON_Annotation& a)
{
    std::string s = utf8(a.PlainText());
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            out.push_back('\n');
            if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

TextMetrics& metrics()
{
    static TextMetrics m;
    return m;
}

double lineStep(const ON_DimStyle&, double h) { return metrics().lineStep * h; }

// Where a block of text `H` tall (letters `h`) has its middle, across the reading direction, from the point it is
// aligned to.
double middleFrom(ON::TextVerticalAlignment v, double H, double h)
{
    switch (v) {
    case ON::TextVerticalAlignment::Top: return -H / 2;
    case ON::TextVerticalAlignment::MiddleOfTop: return -(H / 2 - h / 2);
    case ON::TextVerticalAlignment::BottomOfTop: return -(H / 2 - h);
    case ON::TextVerticalAlignment::Middle: return 0;
    case ON::TextVerticalAlignment::MiddleOfBottom: return H / 2 - h / 2;
    default: return H / 2;  // bottom: the last line's foot on the point
    }
}

}  // namespace

void setTextMetrics(TextMetrics m) { metrics() = std::move(m); }

double roughTextWidth(const std::string& line)
{
    if (metrics().width) return metrics().width(line);
    // In letter (capital) heights, as a sans serif font sets them (its capitals are about 0.72 of the font size):
    // capitals about 0.95, digits 0.78, small letters 0.75, narrow ones 0.31, a space 0.39, wide (CJK) characters 1.39.
    double w = 0;
    for (size_t i = 0; i < line.size();) {
        const unsigned char c = static_cast<unsigned char>(line[i]);
        const int len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (len >= 3) w += 1.39;
        else if (len == 2) w += 0.85;
        else if (c == ' ') w += 0.39;
        else if (std::isupper(c)) w += (c == 'I' ? 0.39 : c == 'M' || c == 'W' ? 1.2 : 0.95);
        else if (std::isdigit(c)) w += 0.78;
        else if (c == 'm' || c == 'w') w += 1.15;
        else if (c == 'i' || c == 'l' || c == 'j' || c == '.' || c == ',' || c == '\'' || c == '|' || c == '!') w += 0.31;
        else w += 0.75;
        i += size_t(len);
    }
    return w;
}

std::unique_ptr<ON_Text> makeText(const std::string& textIn, const ON_Plane& plane, double height)
{
    const std::string text = tidy(textIn);
    if (blank(text)) return nullptr;
    auto t = std::make_unique<ON_Text>();
    if (!t->Create(wide(text), &defaultDimStyle(), plane)) return nullptr;
    t->SetDimensionStyleId(defaultDimStyle().Id());
    if (height > 0 && std::abs(height - defaultDimStyle().TextHeight()) > 1e-12) t->SetTextHeight(&defaultDimStyle(), height);
    return t->IsValid() ? std::move(t) : nullptr;
}

std::unique_ptr<ON_Leader> makeLeader(const std::vector<ON_3dPoint>& pointsIn, const ON_Plane& cplane, const std::string& textIn)
{
    const std::string text = tidy(textIn);
    if (blank(text) || pointsIn.size() < 2) return nullptr;
    std::vector<ON_3dPoint> pts;
    for (const ON_3dPoint& p : pointsIn) {
        const ON_3dPoint q = cplane.ClosestPointTo(p);
        if (pts.empty() || q.DistanceTo(pts.back()) > ON_ZERO_TOLERANCE) pts.push_back(q);
    }
    if (pts.size() < 2) return nullptr;
    ON_Plane pl = cplane;
    pl.SetOrigin(pts.front());
    auto l = std::make_unique<ON_Leader>();
    if (!l->Create(wide(text), &defaultDimStyle(), int(pts.size()), pts.data(), pl, false, 0)) return nullptr;
    l->SetDimensionStyleId(defaultDimStyle().Id());
    return l->IsValid() ? std::move(l) : nullptr;
}

std::unique_ptr<ON_TextDot> makeDot(const ON_3dPoint& at, const std::string& textIn)
{
    const std::string text = tidy(textIn);
    if (blank(text) || !at.IsValid()) return nullptr;
    auto d = std::make_unique<ON_TextDot>(at, wide(text), nullptr);
    return d->IsValid() ? std::move(d) : nullptr;
}

bool isTextAnnotation(const ON_Geometry& g) { return ON_Text::Cast(&g) || ON_Leader::Cast(&g) || ON_TextDot::Cast(&g); }

std::string annotationText(const ON_Geometry& g)
{
    if (const auto* d = ON_TextDot::Cast(&g)) return utf8(ON_wString(d->PrimaryText()));
    if (const auto* t = ON_Text::Cast(&g)) return plain(*t);
    if (const auto* l = ON_Leader::Cast(&g)) return plain(*l);
    return {};
}

std::unique_ptr<ON_Geometry> withText(const ON_Geometry& g, const std::string& textIn, double height)
{
    const std::string text = tidy(textIn);
    if (blank(text)) return nullptr;
    if (const auto* d = ON_TextDot::Cast(&g)) {
        auto out = std::make_unique<ON_TextDot>(*d);
        out->SetPrimaryText(wide(text));
        return out;
    }
    if (const auto* t = ON_Text::Cast(&g)) {
        // A copy keeps its place, style and overrides (a file's text keeps how it looked); then the new words and height.
        std::unique_ptr<ON_Text> copy(new ON_Text(*t));
        if (!copy->ReplaceTextString(wide(text), &defaultDimStyle())) return nullptr;
        if (height > 0) copy->SetTextHeight(&defaultDimStyle(), height);
        return copy;
    }
    if (const auto* l = ON_Leader::Cast(&g)) {
        std::unique_ptr<ON_Leader> copy(new ON_Leader(*l));
        if (!copy->ReplaceTextString(wide(text), &defaultDimStyle())) return nullptr;
        return copy;
    }
    return nullptr;
}

double textHeight(const ON_Annotation& a, const ON_DimStyle& style) { return a.TextHeight(&style); }

DimDrawing textDrawing(const ON_Text& t, const ON_DimStyle& style, double scale)
{
    DimDrawing out;
    const ON_Plane& pl = t.Plane();
    const double h = t.TextHeight(&style) * scale;
    out.textHeight = h;
    out.text = plain(t);
    out.keepAsWritten = true;
    const auto lines = linesOf(out.text);
    const double n = double(lines.size()), step = lineStep(style, h);
    double widest = 0;
    for (const auto& line : lines) widest = std::max(widest, roughTextWidth(line) * h);
    out.textWidth = widest;
    out.blockHeight = h + (n - 1) * step;
    const double y = middleFrom(t.TextVerticalAlignment(&style), out.blockHeight, h);
    switch (t.TextHorizontalAlignment(&style)) {
    case ON::TextHorizontalAlignment::Center: out.textAlign = 0; break;
    case ON::TextHorizontalAlignment::Right: out.textAlign = 1; break;
    default: out.textAlign = -1; break;
    }
    out.textX = pl.xaxis;
    out.textY = pl.yaxis;
    out.textCenter = pl.origin + pl.yaxis * y;
    out.lineMiddle = out.textCenter;
    return out;
}

DimDrawing leaderDrawing(const ON_Leader& l, const ON_DimStyle& style, double scale)
{
    DimDrawing out;
    const ON_Plane& pl = l.Plane();
    const double h = l.TextHeight(&style) * scale;
    out.textHeight = h;
    out.text = plain(l);
    out.keepAsWritten = true;
    std::vector<ON_3dPoint> pts;
    const ON_2dPointArray& p2 = l.Points2d();
    for (int i = 0; i < p2.Count(); ++i) pts.push_back(pl.PointAt(p2[i].x, p2[i].y));
    if (pts.size() < 2) return out;
    out.lines.push_back(pts);
    // The arrow at the first point, coming from the second.
    ON_3dVector in = pts[0] - pts[1];
    in.Unitize();
    const double arrow = l.LeaderArrowSize(&style) * scale;
    const ON_3dVector across = ON_CrossProduct(pl.zaxis, in);
    const ON_3dPoint base = pts[0] - in * arrow;
    out.arrows.push_back({pts[0], base + across * (arrow / 6), base - across * (arrow / 6)});
    // The tail: a short level landing the way the last piece goes (right unless it goes left), the text after it.
    const ON_3dVector last = pts.back() - pts[pts.size() - 2];
    const double side = last * pl.xaxis < 0 ? -1 : 1;
    ON_3dPoint end = pts.back();
    if (l.LeaderHasLanding(&style)) {
        const ON_3dPoint landed = end + pl.xaxis * (side * l.LeaderLandingLength(&style) * scale);
        out.lines.push_back({end, landed});
        end = landed;
    }
    const auto lines = linesOf(out.text);
    const double n = double(lines.size());
    double widest = 0;
    for (const auto& line : lines) widest = std::max(widest, roughTextWidth(line) * h);
    out.textWidth = widest;
    out.blockHeight = h + (n - 1) * lineStep(style, h);
    // Level with the landing as the style says (DNURBS's: the block's middle), starting just past it.
    out.textAlign = side > 0 ? -1 : 1;
    out.textX = pl.xaxis;
    out.textY = pl.yaxis;
    out.textCenter = end + pl.xaxis * (side * l.TextGap(&style) * scale) +
                     pl.yaxis * middleFrom(l.LeaderTextVerticalAlignment(&style), out.blockHeight, h);
    out.lineMiddle = out.textCenter;
    return out;
}

ON_2dVector dotHalfSize(const ON_TextDot& dot)
{
    const double px = std::max(ON_TextDot::MinimumHeightInPoints, dot.HeightInPoints());
    const auto lines = linesOf(utf8(ON_wString(dot.PrimaryText())));
    double widest = 0;
    for (const auto& line : lines) widest = std::max(widest, roughTextWidth(line) * px * 0.72);
    const double pad = 0.35 * px;
    return ON_2dVector(widest / 2 + pad, (px * 1.2 * double(lines.size())) / 2 + pad / 2);
}

}  // namespace dn
