// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 57, card 57D (docs/commands/batch57_plan.md, "57D 导出"): sheets written out: one multi-page vector PDF (core/
// Print.h's writer, true scale: a page is its paper in millimetres), or SVG files (millimetres, one per sheet, grouped by
// what each line is). Pictures (PNG) are the window's (src/SheetPaint.h).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/Assets.h"
#include "core/DrawingSheets.h"

namespace dn::drawings {

namespace {

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.3f", std::abs(v) < 5e-4 ? 0.0 : v);
    std::string s = b;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s.empty() || s == "-0" ? "0" : s;
}

std::string hex(const ON_Color& c)
{
    char b[8];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return b;
}

std::string escape(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else o += c;
    }
    return o;
}

std::string base64(const std::string& in)
{
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const unsigned v = (unsigned char)in[i] << 16 | (unsigned char)in[i + 1] << 8 | (unsigned char)in[i + 2];
        out += t[v >> 18 & 63], out += t[v >> 12 & 63], out += t[v >> 6 & 63], out += t[v & 63];
    }
    if (i < in.size()) {
        unsigned v = (unsigned char)in[i] << 16;
        if (i + 1 < in.size()) v |= (unsigned char)in[i + 1] << 8;
        out += t[v >> 18 & 63], out += t[v >> 12 & 63];
        out += i + 1 < in.size() ? t[v >> 6 & 63] : '=';
        out += '=';
    }
    return out;
}

}  // namespace

std::string sheetSvg(const PrintSheet& page)
{
    const double H = page.height;
    auto X = [](double x) { return num(x); };
    auto Y = [&](double y) { return num(H - y); };
    std::ostringstream o;
    o << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\""
      << num(page.width) << "mm\" height=\"" << num(H) << "mm\" viewBox=\"0 0 " << num(page.width) << " " << num(H) << "\">\n";
    o << "<title>" << escape(page.name) << "</title>\n<rect width=\"" << num(page.width) << "\" height=\"" << num(H) << "\" fill=\"#ffffff\"/>\n";
    for (const PrintImage& im : page.images) {
        assets::Image img;
        img.width = im.width, img.height = im.height;
        img.rgba.resize(size_t(im.width) * size_t(im.height) * 4);
        for (size_t i = 0; i < size_t(im.width) * size_t(im.height); ++i) {
            img.rgba[i * 4] = im.rgb[i * 3], img.rgba[i * 4 + 1] = im.rgb[i * 3 + 1], img.rgba[i * 4 + 2] = im.rgb[i * 3 + 2], img.rgba[i * 4 + 3] = 255;
        }
        o << "<image x=\"" << X(im.rect.m_min.x) << "\" y=\"" << Y(im.rect.m_max.y) << "\" width=\"" << num(im.rect.m_max.x - im.rect.m_min.x)
          << "\" height=\"" << num(im.rect.m_max.y - im.rect.m_min.y) << "\" preserveAspectRatio=\"none\" xlink:href=\"data:image/png;base64,"
          << base64(assets::encodePng(img)) << "\"/>\n";
    }
    // Paths in their order, a group for each run of one kind (so the painting order stays as it is).
    std::string open;
    auto group = [&](const std::string& layer) {
        const std::string l = layer.empty() ? std::string("sheet") : layer;
        if (l == open) return;
        if (!open.empty()) o << "</g>\n";
        o << "<g class=\"" << escape(l) << "\">\n";
        open = l;
    };
    auto ring = [&](const std::vector<ON_2dPoint>& r, bool close) {
        std::string d;
        for (size_t i = 0; i < r.size(); ++i) d += (i ? " L" : "M") + X(r[i].x) + " " + Y(r[i].y);
        if (close) d += " Z";
        return d;
    };
    for (const PrintPath& p : page.paths) {
        if (p.points.size() < 2) continue;
        group(p.layer);
        if (p.filled) {
            std::string d = ring(p.points, true);
            for (const auto& h : p.holes)
                if (h.size() > 2) d += " " + ring(h, true);
            o << "<path d=\"" << d << "\" fill=\"" << hex(p.color) << "\" fill-rule=\"evenodd\" stroke=\"none\"/>\n";
            continue;
        }
        o << "<path d=\"" << ring(p.points, p.closed) << "\" fill=\"none\" stroke=\"" << hex(p.color) << "\" stroke-width=\"" << num(p.width)
          << "\" stroke-linecap=\"round\" stroke-linejoin=\"round\"";
        if (!p.dash.empty()) {
            o << " stroke-dasharray=\"";
            for (size_t i = 0; i < p.dash.size(); ++i) o << (i ? "," : "") << num(p.dash[i]);
            o << "\"";
        }
        o << "/>\n";
    }
    for (const PrintText& t : page.texts) {
        group(t.layer.empty() ? std::string("text") : t.layer);
        // Capital height to font size as the PDF does (Helvetica's capitals are 0.718 of its size).
        const double size = t.height / 0.718;
        o << "<text x=\"" << X(t.at.x) << "\" y=\"" << Y(t.at.y) << "\" font-family=\"Helvetica, Arial, 'PingFang SC', sans-serif\" font-size=\""
          << num(size) << "\" fill=\"" << hex(t.color) << "\"" << (t.bold ? " font-weight=\"bold\"" : "");
        if (std::abs(t.angle) > 1e-9) o << " transform=\"rotate(" << num(-t.angle * 180 / ON_PI) << " " << X(t.at.x) << " " << Y(t.at.y) << ")\"";
        o << ">" << escape(t.text) << "</text>\n";
    }
    if (!open.empty()) o << "</g>\n";
    o << "</svg>\n";
    return o.str();
}

bool writeSheets(const std::vector<RenderedSheet>& sheets, const std::string& path, std::vector<std::string>* written, std::string* why, int dpi)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (sheets.empty()) return fail("no sheets to write");
    const std::filesystem::path p = std::filesystem::path(path);
    std::string ext = p.extension().string();
    for (auto& c : ext) c = char(std::tolower((unsigned char)c));
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    if (ext == ".pdf") {
        std::vector<PrintSheet> pages;
        for (const auto& s : sheets) pages.push_back(s.page);
        std::string err;
        if (!writePdf(pages, path, &err)) return fail(path + ": " + err);
        if (written) written->push_back(path);
        return true;
    }
    if (ext == ".png") {
        if (!pictureWriter()) return fail("pictures (.png) are painted by the window; write .pdf or .svg here");
        for (size_t i = 0; i < sheets.size(); ++i) {
            std::filesystem::path out = p;
            if (sheets.size() > 1) out = p.parent_path() / (p.stem().string() + "-" + std::to_string(i + 1) + ".png");
            std::string err;
            if (!pictureWriter()(sheets[i].page, out.string(), dpi, &err)) return fail(err.empty() ? out.string() + ": cannot be written" : err);
            if (written) written->push_back(out.string());
        }
        return true;
    }
    if (ext == ".svg") {
        for (size_t i = 0; i < sheets.size(); ++i) {
            std::filesystem::path out = p;
            if (sheets.size() > 1) out = p.parent_path() / (p.stem().string() + "-" + std::to_string(i + 1) + ".svg");
            std::ofstream f(out, std::ios::binary);
            const std::string text = sheetSvg(sheets[i].page);
            f.write(text.data(), std::streamsize(text.size()));
            if (!f) return fail(out.string() + ": cannot be written");
            if (written) written->push_back(out.string());
        }
        return true;
    }
    return fail("the path ends in .pdf, .svg or .png");
}

}  // namespace dn::drawings
