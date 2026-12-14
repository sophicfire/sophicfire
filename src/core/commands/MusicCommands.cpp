// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64A (docs/commands/batch64_music_space.md, "64A 读乐谱"): ReadMusic, a score read into the model as data.
//   ReadMusic [Name=bwv846] "/path/score.musicxml"   a .mid, .midi, .musicxml, .xml or .mxl file read (core/Music.h) and
//                                                    kept in the document under its name (default: the file's name; the
//                                                    same name again replaces it): not geometry, saved in the 3dm, read by
//                                                    the Read Music node (Name=) and MCP's read_music.
// Browse (or no path, at the window) asks for the file. Name is not remembered between runs; each run is one undo step.
#include <algorithm>
#include <cctype>
#include <string>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Music.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimmedOf(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    return s.substr(a);
}

class ReadMusicCommand : public Command {
public:
    const char* name() const override { return "ReadMusic"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::string path;
        take(args, path);
        if (!path.empty()) {
            m_path = path;
            if (ctx.optionsWaiting) return cont(true);  // more options follow: read on the Enter after them
            return read(ctx);
        }
        if (ctx.windows() && ctx.askFileToOpen) {
            const auto f = ctx.askFileToOpen(tr("Read a score (MIDI or MusicXML)"), ".mid *.midi *.musicxml *.xml *.mxl");
            if (!f) return {Step::State::Cancelled, {}, {}};
            m_path = *f;
            return read(ctx);
        }
        return cont(false);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (!m_path.empty()) return read(ctx);
            return {Step::State::Cancelled, {}, tr("ReadMusic: no file given.")};
        }
        if (in.kind != Input::Kind::Text) return cont(false);
        const std::string t = trimmedOf(in.text);
        if (lowerOf(t) == "browse") {
            if (!ctx.askFileToOpen || !ctx.windows()) return cont(false, tr("Type the file's path."));
            const auto f = ctx.askFileToOpen(tr("Read a score (MIDI or MusicXML)"), ".mid *.midi *.musicxml *.xml *.mxl");
            if (!f) return cont(false);
            m_path = *f;
            return read(ctx);
        }
        std::string path;
        take(t, path);
        if (path.empty()) return cont(!m_path.empty());
        m_path = path;
        if (ctx.optionsWaiting) return cont(true);
        return read(ctx);
    }

private:
    std::string m_path, m_name;

    // Words of a line: Name=... set, the rest (quotes taken off) the path.
    void take(const std::string& s, std::string& path)
    {
        std::string rest;
        size_t i = 0;
        while (i < s.size()) {
            while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
            if (i >= s.size()) break;
            size_t j = i;
            if (s[i] == '"') {
                j = s.find('"', i + 1);
                j = j == std::string::npos ? s.size() : j + 1;
            } else
                while (j < s.size() && !std::isspace(static_cast<unsigned char>(s[j]))) ++j;
            std::string w = s.substr(i, j - i);
            i = j;
            if (w.size() > 5 && lowerOf(w.substr(0, 5)) == "name=") {
                m_name = w.substr(5);
                if (m_name.size() > 1 && m_name.front() == '"' && m_name.back() == '"') m_name = m_name.substr(1, m_name.size() - 2);
                continue;
            }
            if (w.size() > 1 && w.front() == '"' && w.back() == '"') w = w.substr(1, w.size() - 2);
            if (!rest.empty()) rest += ' ';
            rest += w;
        }
        path = trimmedOf(rest);
    }

    Step cont(bool haveFile, std::string msg = {}) const
    {
        Prompt p;
        p.text = haveFile ? tr("Press Enter to read %1", m_path) : tr("Score file to read (.mid, .musicxml, .xml, .mxl)");
        p.options = {{"Browse", {}}, {"Name", m_name}};
        p.enterAfterOptions = haveFile;
        return {Step::State::Continue, p, std::move(msg)};
    }

    Step read(CommandContext& ctx)
    {
        music::Score s;
        std::string why;
        if (!music::readMusicFile(m_path, s, why)) return {Step::State::Cancelled, {}, "ReadMusic: " + why};
        if (!m_name.empty()) s.name = m_name;
        const std::vector<std::string> before = music::scoreNames(ctx.doc);
        const bool replaces = std::find(before.begin(), before.end(), s.name) != before.end();
        music::keepScore(ctx.doc, s, "ReadMusic");
        std::string said = (replaces ? "Read again (replaced): " : "Read: ") + music::summary(s) + ".";
        if (!s.notes.empty()) {
            said += " Notes:";
            for (size_t i = 0; i < s.notes.size() && i < 8; ++i) said += (i ? "; " : " ") + s.notes[i];
            if (s.notes.size() > 8) said += "; ...";
            said += ".";
        }
        said += " Kept in the model as \"" + s.name + "\" (Read Music node Name=, MCP read_music).";
        return {Step::State::Done, {}, said};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ReadMusic", dn::ReadMusicCommand())
