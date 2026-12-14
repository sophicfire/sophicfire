// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Tr.h"

namespace dn {

namespace {

std::function<std::string(const char*)>& translator()
{
    static std::function<std::string(const char*)> t;
    return t;
}

LanguageStore& store()
{
    // Without a window (the tests): English, and a choice kept for this run only.
    static std::string chosen = "en";
    static LanguageStore s{[] { return std::string("en"); }, [] { return chosen; },
                           [](const std::string& l) { chosen = l; }};
    return s;
}

}  // namespace

std::string tr(const char* source)
{
    if (!source) return {};
    if (const auto& t = translator()) {
        std::string out = t(source);
        if (!out.empty()) return out;
    }
    return source;
}

std::string trArgs(const char* source, const std::vector<std::string>& args)
{
    const std::string text = tr(source);
    std::string out;
    out.reserve(text.size() + 16);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 1 < text.size() && text[i + 1] >= '1' && text[i + 1] <= '9') {
            const size_t k = size_t(text[i + 1] - '1');
            if (k < args.size()) {
                out += args[k];
                ++i;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

void setTranslator(std::function<std::string(const char*)> translate) { translator() = std::move(translate); }

void setLanguageStore(LanguageStore s) { store() = std::move(s); }

const LanguageStore& languageStore() { return store(); }

}  // namespace dn
