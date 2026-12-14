// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// AI render's prompt templates (docs/commands/ai_render.md): the built-in ones (data/ai_render/templates.json) and the
// user's own (one JSON file each in a folder), and the prompt a template makes with the blanks filled, in Chinese for the
// person and English for the picture model. Qt Core only.

#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

namespace airender {

struct Words {
    QString zh, en;
    QString in(bool zh) const { return zh ? this->zh : en; }
};

// A blank of the prompts: its name, the usual choices; any text may be written instead.
struct Field {
    QString key;
    Words label;
    QVector<Words> options;
};

struct Template {
    QString id;
    Words category, name, view;  // view: what view suits it (may be empty)
    QString mode = QStringLiteral("view");         // the picture's display mode: view (the viewport's own), Shaded (a white model), Rendered (colours), Wireframe, Technical
    QString background = QStringLiteral("white");  // white, black, transparent, view
    QString ratio = QStringLiteral("view");        // the picture's shape: view, or "w:h" such as 16:9 (修正 2026-11-19)
    Words avoid;                                   // what the picture must not have (a negative prompt), added after the prompt
    QMap<QString, Words> values;  // each blank's starting words (from "defaults", an option's index, or own words)
    Words prompt;                 // with {key} for each blank
    bool mine = false;            // the user's own
    QString file;                 // mine: its file
};

struct Library {
    QVector<Field> fields;
    QVector<Template> templates;
    const Template* find(const QString& id) const;
    const Field* field(const QString& key) const;
};

// Reads the built-in templates (the JSON above). False with `why`.
bool load(const QByteArray& json, Library& lib, QString* why = nullptr);
// Adds the user's own templates from `folder` (each *.json one template, as saveMine writes it); returns how many.
int loadMine(const QString& folder, Library& lib);
// The prompt with every {key} replaced by `values`' words in that language (a blank without a value: its first option).
QString fill(const Template& t, const Library& lib, const QMap<QString, Words>& values, bool zh);
// Saves `t` (its prompts as they are now, its values, its picture settings) as one of the user's own, in `folder`, under
// its name; its id becomes "mine.<name>". The file, or empty with `why`.
QString saveMine(const QString& folder, Template t, QString* why = nullptr);

}  // namespace airender
