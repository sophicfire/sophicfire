// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 64A (docs/commands/batch64_music_space.md, "64A 读乐谱"): MCP's `read_music` tool, on the bridge's side. op=read reads
// a score file (MIDI, MusicXML, .mxl) into the model as data (as ReadMusic does), or says what a kept score holds;
// op=events gives its event table, filtered. The window does the work (cmd "read_music", MainWindowMusic.cpp). Card 64B
// adds summary, motifs and form.

#include <QJsonObject>
#include <QString>

#include <functional>
#include <optional>

namespace dnmcp::music {

using Ask = std::function<QJsonObject(const QJsonObject&)>;

QJsonObject tool();
extern const char* const kInstructions;
extern const char* const kExampleArguments;
extern const char* const kExampleNote;
std::optional<QJsonObject> call(const Ask& ask, const QString& name, const QJsonObject& args);

}  // namespace dnmcp::music
