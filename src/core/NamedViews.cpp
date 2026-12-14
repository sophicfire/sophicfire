// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/NamedViews.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace dn {

namespace {
std::string folded(const std::string& s)
{
    std::string o;
    for (char c : s) o += c == '_' ? ' ' : char(std::tolower(static_cast<unsigned char>(c)));
    return o;
}
}  // namespace

int namedViewIndex(const std::vector<NamedView>& list, const std::string& name)
{
    for (size_t i = 0; i < list.size(); ++i)
        if (folded(list[i].name) == folded(name)) return int(i);
    return -1;
}

std::vector<NamedView> withNamedView(std::vector<NamedView> list, NamedView v)
{
    const int i = namedViewIndex(list, v.name);
    if (i >= 0) list[size_t(i)] = std::move(v);
    else list.push_back(std::move(v));
    return list;
}

std::string nextNamedViewName(const std::vector<NamedView>& list)
{
    for (int i = 1;; ++i) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "View %02d", i);
        if (namedViewIndex(list, buf) < 0) return buf;
    }
}

std::string toBase64(const std::vector<unsigned char>& bytes)
{
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const unsigned v = (unsigned(bytes[i]) << 16) | (i + 1 < bytes.size() ? unsigned(bytes[i + 1]) << 8 : 0u) |
                           (i + 2 < bytes.size() ? unsigned(bytes[i + 2]) : 0u);
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += i + 1 < bytes.size() ? table[(v >> 6) & 63] : '=';
        out += i + 2 < bytes.size() ? table[v & 63] : '=';
    }
    return out;
}

std::vector<unsigned char> fromBase64(const std::string& text)
{
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<unsigned char> out;
    unsigned acc = 0;
    int bits = 0;
    for (char c : text) {
        const int v = value(c);
        if (v < 0) continue;  // '=' and anything else
        acc = (acc << 6) | unsigned(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<unsigned char>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

bool namedCPlanesInFile(const std::string& pathUtf8, std::vector<std::pair<std::string, ON_Plane>>& out, std::string* error)
{
    ONX_Model model;
    ON_wString logBuffer;
    ON_TextLog log(logBuffer);
    if (!model.Read(pathUtf8.c_str(), &log)) {
        if (error) *error = "could not read " + pathUtf8;
        return false;
    }
    out.clear();
    for (int i = 0; i < model.m_settings.m_named_cplanes.Count(); ++i) {
        const ON_3dmConstructionPlane& cp = model.m_settings.m_named_cplanes[i];
        if (!cp.m_plane.IsValid()) continue;
        const ON_String s(cp.m_name);
        out.emplace_back(std::string(static_cast<const char*>(s)), cp.m_plane);
    }
    return true;
}

}  // namespace dn
