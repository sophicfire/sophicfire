// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 66S-1: what the scale-free tools' commands share (ScaleToolCommands.cpp, ScaleKeepCommands.cpp): the Scale
// option and number options that start from the scale's defaults (Auto) on every run.

#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/ScaleToolsDoc.h"

namespace dn::scaletools {

std::string lowerWord(std::string t);
std::string numText(double v, int decimals = 4);
std::pair<std::string, std::string> splitOpt(const std::string& text);
// The ids selected now that `want` takes.
std::vector<ObjectId> selectedWhere(const Document& doc, const std::function<bool(const Object&)>& want);

// A command with a Scale option and number options (NaN: Auto, the scale's default), each its own name.
class ScaleToolCommand : public Command {
protected:
    struct NumSpec {
        std::string name;
        double min = 0;
        bool above = false;     // strictly above min
        bool whole = false;     // a whole number (a count)
        std::string ask;        // the prompt when asked alone
        double value = NAN;     // NaN: Auto
    };
    std::vector<NumSpec> m_nums;
    std::string m_asking, m_why;

    // The remembered Scale ("Auto" or an id), per command.
    virtual std::string& scaleSetting() const = 0;
    // A command's own option (its name matched already, the value after '='); true when it was one.
    virtual bool ownOption(const std::string& /*name*/, const std::string& /*value*/) { return false; }
    virtual std::vector<std::string> ownOptionNames() const { return {}; }
    virtual std::vector<OptionState> ownOptions() const { return {}; }

    void addNum(const std::string& name, const std::string& ask, double min = 0, bool above = false, bool whole = false);
    // The value given, else `fallback`.
    double num(const std::string& name, double fallback) const;
    bool given(const std::string& name) const;
    // Reads one typed option; true when it was an option (m_why set when its value was refused).
    bool option(const std::string& text);
    void options(const std::string& args);
    std::vector<OptionState> promptOptions() const;
    // Escape, a value for the option being asked, an option typed: handled (the Step to return set); false otherwise.
    bool common(const Input& in, Step& step, const std::function<Prompt()>& prompt);
    std::string askingText() const;
};

}  // namespace dn::scaletools
