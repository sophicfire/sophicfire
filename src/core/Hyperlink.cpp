// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 20, scripting_extensions card (docs/commands/scripting_extensions.md): Hyperlink's links.
#include "core/Hyperlink.h"

#include <algorithm>
#include <cctype>

namespace dn {

namespace {
std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    std::string t = s.substr(a, b - a);
    if (t.size() > 1 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
    return t;
}

// The scheme ("https") of "https://...", lower case; empty when there is none.
std::string schemeOf(const std::string& s)
{
    const size_t colon = s.find(':');
    if (colon == std::string::npos || colon == 0) return {};
    for (size_t i = 0; i < colon; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (!(std::isalnum(c) || c == '+' || c == '-' || c == '.')) return {};
    }
    if (!std::isalpha(static_cast<unsigned char>(s[0]))) return {};
    // "localhost:8080" or "example.com:80/x" are a host and port, not a scheme: digits right after the colon.
    if (colon + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[colon + 1]))) return {};
    return lower(s.substr(0, colon));
}
}  // namespace

bool hyperlinkOpens(const std::string& url)
{
    const std::string scheme = schemeOf(url);
    if (scheme == "http" || scheme == "https") return url.size() > scheme.size() + 3 && url.compare(scheme.size(), 3, "://") == 0;
    if (scheme == "mailto") return url.size() > 7;
    return false;
}

std::string hyperlinkOf(const std::string& typed, std::string* why)
{
    const std::string t = trimmed(typed);
    auto refuse = [why](const std::string& reason) {
        if (why) *why = reason;
        return std::string();
    };
    if (t.empty()) return refuse("No link given.");
    if (std::any_of(t.begin(), t.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }))
        return refuse("A link has no spaces in it.");
    const std::string scheme = schemeOf(t);
    if (!scheme.empty()) {
        if (hyperlinkOpens(t)) return t;
        return refuse("Only http, https and mailto links are kept (" + scheme + ": could start a program on this computer).");
    }
    // A mail address.
    if (const size_t at = t.find('@'); at != std::string::npos && at > 0 && t.find('.', at) != std::string::npos && t.find('/') == std::string::npos)
        return "mailto:" + t;
    // A host name with a dot (www.example.com, example.com/page, localhost:8080 is left out on purpose: no dot).
    const size_t end = std::min(t.find('/'), t.size());
    const std::string host = t.substr(0, end);
    if (host.find('.') != std::string::npos && host.front() != '.' && host.back() != '.') return "https://" + t;
    return refuse("\"" + t + "\" is not a link (type it as https://...).");
}

const Object* firstLinked(const Document& doc, const std::vector<ObjectId>& ids)
{
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id); o && !o->url.empty()) return o;
    return nullptr;
}

}  // namespace dn
