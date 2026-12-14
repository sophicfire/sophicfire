// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card OPT-CLICK (docs/commands/batch46_plan.md): a modifier, cloner or effector parameter shown as a prompt option of a
// Name=Value command, so clicking it on the command line asks for its value (CommandRunner, OptionState::kind).

#include <string>
#include <utility>
#include <vector>

#include "core/Command.h"
#include "core/Modifiers.h"

namespace dn {

// The kind of option a parameter's type is: numbers typed, Yes/No flipped, points and directions clicked or typed, the
// rest (text, an object as #id) typed.
inline OptionState::Kind optionKindOf(ModParamType t)
{
    switch (t) {
    case ModParamType::Number:
    case ModParamType::Integer: return OptionState::Kind::Number;
    case ModParamType::Bool: return OptionState::Kind::Toggle;
    case ModParamType::Point:
    case ModParamType::Vector: return OptionState::Kind::Point;
    default: return OptionState::Kind::Text;
    }
}

// A parameter as an option: its name, the value shown (empty for objects, planes and point lists, which have no short
// text), its kind; with choices, a Choice.
inline OptionState paramOption(const std::string& name, ModParamType t, std::string value, std::vector<std::string> choices = {})
{
    if (t == ModParamType::Geometry || t == ModParamType::Plane || t == ModParamType::Points) value.clear();
    OptionState o{name, std::move(value), std::move(choices)};
    o.kind = o.choices.empty() ? optionKindOf(t) : OptionState::Kind::Choice;
    return o;
}

// A plain option given a kind (Mode=, Layer=, Move= ...).
inline OptionState valueOption(const std::string& name, std::string value, OptionState::Kind kind, std::vector<std::string> choices = {})
{
    OptionState o{name, std::move(value), std::move(choices)};
    o.kind = kind;
    return o;
}

}  // namespace dn
