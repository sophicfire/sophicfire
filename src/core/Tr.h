// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Interface languages (docs/commands/languages.md).
//
// Text shown to the user is written in English, the source language, and wrapped: `dn::tr("Start of line")`. The
// window installs a translator at start-up (Qt's, reading translations/dnurbs_zh_CN.ts compiled in); without one (the
// tests, or English chosen) the English source is shown. A sentence without a translation shows its English source.
//
// Numbers and names go in through placeholders, so a translation can put them where its language wants them:
// `dn::tr("%1 curves joined into %2", n, m)`. Placeholders are %1 to %9; arguments are strings or numbers already
// formatted the way they should read (lengthText, say).
//
// Command names and option names are never translated: they are what is typed, in macros and scripts too.

#include <functional>
#include <string>
#include <type_traits>
#include <vector>

namespace dn {

// The English source in the interface's language (the source itself when there is no translation).
std::string tr(const char* source);

// With placeholders %1..%9 replaced by `args` in order (after translating).
std::string trArgs(const char* source, const std::vector<std::string>& args);

namespace detail {
inline std::string trText(const std::string& s) { return s; }
inline std::string trText(const char* s) { return s ? s : ""; }
template <class T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
std::string trText(T v)
{
    return std::to_string(v);
}
}  // namespace detail

template <class A, class... Rest>
std::string tr(const char* source, const A& first, const Rest&... rest)
{
    return trArgs(source, {detail::trText(first), detail::trText(rest)...});
}

// The window's translator: given an English source, its translation, or an empty string when there is none.
void setTranslator(std::function<std::string(const char*)> translate);

// The language chosen for the interface, "en" or "zh_CN" (Language, Settings > General > Language). The window
// installs where it is kept (`setLanguageStore`); it takes effect at the next start.
struct LanguageStore {
    std::function<std::string()> current;       // the language in use now
    std::function<std::string()> chosen;        // the language the next start will use
    std::function<void(const std::string&)> choose;
};
void setLanguageStore(LanguageStore store);
const LanguageStore& languageStore();

}  // namespace dn
