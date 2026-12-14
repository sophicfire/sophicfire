// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Language (docs/commands/languages.md): the interface's language, Chinese or English, used from the next start.
// The options are the languages' English names, typed the same in either language: `Language English`.

#include <cctype>

#include "core/Command.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string lower(const std::string& s)
{
    std::string out;
    for (char c : s) out += char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// A language's name, written in that language.
std::string shownName(const std::string& code) { return code == "zh_CN" ? "中文" : "English"; }  // i18n: as is (each language by its own name)

// "zh_CN" / "en" for a typed option (a unique beginning will do), or "" when it names none.
std::string codeFor(const std::string& typed)
{
    const std::string t = lower(typed);
    if (t.empty()) return {};
    if (std::string("chinese").rfind(t, 0) == 0 || t == "zh" || t == "zh_cn" || t == "中文") return "zh_CN";  // i18n: as is (each language by its own name)
    if (std::string("english").rfind(t, 0) == 0 || t == "en") return "en";
    return {};
}

class LanguageCommand : public Command {
public:
    const char* name() const override { return "Language"; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext&, const std::string& args) override
    {
        if (!args.empty()) {
            const std::string code = codeFor(args);
            if (code.empty()) return {Step::State::Cancelled, {}, tr("Unknown language: %1", args)};
            return choose(code);
        }
        return {Step::State::Continue, prompt(), {}};
    }

    Step input(CommandContext&, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            const std::string code = codeFor(in.text);
            if (!code.empty()) return choose(code);
            return {Step::State::Continue, prompt(), tr("Unknown language: %1", in.text)};
        }
        return {Step::State::Continue, prompt(), {}};
    }

private:
    Prompt prompt() const
    {
        const LanguageStore& s = languageStore();
        Prompt p;
        p.text = tr("Interface language (now %1, after restart %2)", shownName(s.current()), shownName(s.chosen()));
        p.options = {{"Chinese", ""}, {"English", ""}};
        return p;
    }

    Step choose(const std::string& code)
    {
        const LanguageStore& s = languageStore();
        s.choose(code);
        if (code == s.current()) return {Step::State::Done, {}, tr("The interface stays in %1.", shownName(code))};
        return {Step::State::Done, {}, tr("Restart Sophicfire to switch the interface to %1.", shownName(code))};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Language", dn::LanguageCommand())
