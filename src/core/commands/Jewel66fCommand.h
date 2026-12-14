// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66F: what the Chain, Clasp, NamePendant and NameRing commands share - card 66S-1's Scale and number options
// (ScaleToolCommand) plus word options and free text options (Text="two words" keeps its spaces).

#include <map>
#include <string>
#include <vector>

#include "core/commands/ScaleToolCommands.h"

namespace dn::jewel66f {

class Command66F : public scaletools::ScaleToolCommand {
protected:
    struct WordOpt {
        std::string name;
        std::vector<std::string> values;
        std::string value;
    };
    std::vector<WordOpt> m_words;
    std::vector<std::pair<std::string, std::string>> m_free;  // name, value

    void addWord(const std::string& name, std::vector<std::string> values, std::string start)
    {
        m_words.push_back({name, std::move(values), std::move(start)});
    }
    void addFree(const std::string& name, std::string start) { m_free.push_back({name, std::move(start)}); }
    const std::string& word(const std::string& name) const
    {
        static const std::string none;
        for (const auto& w : m_words)
            if (w.name == name) return w.value;
        return none;
    }
    void setWord(const std::string& name, const std::string& v)
    {
        for (auto& w : m_words)
            if (w.name == name) w.value = v;
    }
    const std::string& freeValue(const std::string& name) const
    {
        static const std::string none;
        for (const auto& f : m_free)
            if (f.first == name) return f.second;
        return none;
    }
    bool isFree(const std::string& name) const
    {
        for (const auto& f : m_free)
            if (scaletools::lowerWord(f.first) == scaletools::lowerWord(name)) return true;
        return false;
    }
    bool setFree(const std::string& name, std::string v)
    {
        for (auto& f : m_free) {
            if (scaletools::lowerWord(f.first) != scaletools::lowerWord(name)) continue;
            // Shown as typed (the runner checks an option typed with the name took by comparing what the prompt shows).
            m_shown[f.first] = v;
            if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
            f.second = v;
            return true;
        }
        return false;
    }
    std::map<std::string, std::string> m_shown;
    // Free options (Name="a b" or Name=word) taken out of the line first, the rest read as options.
    void readLine(const std::string& args)
    {
        std::string rest = args;
        for (const auto& f : m_free) {
            for (const std::string& key : {f.first + "=", scaletools::lowerWord(f.first) + "="}) {
                const auto at = rest.find(key);
                if (at == std::string::npos || (at > 0 && rest[at - 1] != ' ')) continue;
                size_t b = at + key.size(), e;
                if (b < rest.size() && (rest[b] == '"' || rest[b] == '\'')) {
                    e = rest.find(rest[b], b + 1);
                    if (e == std::string::npos) e = rest.size();
                    setFree(f.first, rest.substr(b + 1, e - b - 1));
                    ++e;
                } else {
                    e = rest.find(' ', b);
                    if (e == std::string::npos) e = rest.size();
                    setFree(f.first, rest.substr(b, e - b));
                }
                rest.erase(at, e - at);
                break;
            }
        }
        options(rest);
    }
    std::vector<std::string> ownOptionNames() const override
    {
        std::vector<std::string> n;
        for (const auto& w : m_words) n.push_back(w.name);
        for (const auto& f : m_free) n.push_back(f.first);
        return n;
    }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        if (isFree(name)) {
            if (value.empty()) return m_asking = name, true;
            return setFree(name, value), true;
        }
        for (auto& w : m_words) {
            if (w.name != name) continue;
            if (value.empty()) {
                if (w.values.size() == 2 && w.values[0] == "Yes") return w.value = w.value == "Yes" ? "No" : "Yes", true;
                return m_asking = name, true;
            }
            const std::string t = scaletools::lowerWord(value);
            int n = 0;
            std::string pick;
            for (const auto& v : w.values) {
                if (scaletools::lowerWord(v) == t) {
                    pick = v, n = 1;
                    break;
                }
                if (!t.empty() && scaletools::lowerWord(v).rfind(t, 0) == 0) pick = v, ++n;
            }
            if (n != 1) {
                std::string all;
                for (size_t i = 0; i < w.values.size(); ++i) all += (i ? ", " : "") + w.values[i];
                return m_why = name + ": " + all + ".", true;
            }
            w.value = pick;
            return true;
        }
        return false;
    }
    std::vector<OptionState> ownOptions() const override
    {
        std::vector<OptionState> o;
        for (const auto& w : m_words) o.push_back({w.name, w.value, w.values});
        for (const auto& f : m_free) {
            const auto s = m_shown.find(f.first);
            o.push_back({f.first, f.second.empty() ? std::string("Auto") : s != m_shown.end() ? s->second : f.second});
        }
        return o;
    }
    std::string askText() const
    {
        for (const auto& w : m_words)
            if (w.name == m_asking) {
                std::string all;
                for (size_t i = 0; i < w.values.size(); ++i) all += (i ? ", " : "") + w.values[i];
                return w.name + " (" + all + ")";
            }
        if (isFree(m_asking)) return m_asking;
        return askingText();
    }
    // A free option asked alone and answered with a line of text.
    bool freeAnswer(const Input& in)
    {
        if (m_asking.empty() || in.kind != Input::Kind::Text || !isFree(m_asking)) return false;
        setFree(m_asking, in.text);
        m_asking.clear();
        return true;
    }
};

}  // namespace dn::jewel66f
