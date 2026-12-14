// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "AiRender.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

namespace airender {

namespace {

Words wordsOf(const QJsonValue& v) { return {v.toObject().value(QStringLiteral("zh")).toString(), v.toObject().value(QStringLiteral("en")).toString()}; }
QJsonObject toJson(const Words& w) { return {{"zh", w.zh}, {"en", w.en}}; }

Template templateOf(const QJsonObject& o, const QVector<Field>& fields)
{
    Template t;
    t.id = o.value(QStringLiteral("id")).toString();
    t.category = wordsOf(o.value(QStringLiteral("category")));
    t.name = wordsOf(o.value(QStringLiteral("name")));
    t.view = wordsOf(o.value(QStringLiteral("view")));
    const QJsonObject image = o.value(QStringLiteral("image")).toObject();
    t.mode = image.value(QStringLiteral("mode")).toString(t.mode);
    t.background = image.value(QStringLiteral("background")).toString(t.background);
    t.ratio = image.value(QStringLiteral("ratio")).toString(t.ratio);
    t.prompt = wordsOf(o.value(QStringLiteral("prompt")));
    t.avoid = wordsOf(o.value(QStringLiteral("avoid")));
    // Each blank's start: an option's index, or words of its own ({"zh":…, "en":…}).
    const QJsonObject defaults = o.value(QStringLiteral("defaults")).toObject();
    for (const Field& f : fields) {
        const QJsonValue d = defaults.value(f.key);
        if (d.isObject()) t.values[f.key] = wordsOf(d);
        else if (!f.options.isEmpty()) t.values[f.key] = f.options.value(std::clamp(d.toInt(0), 0, int(f.options.size()) - 1));
    }
    return t;
}

}  // namespace

const Template* Library::find(const QString& id) const
{
    for (const Template& t : templates)
        if (t.id == id) return &t;
    return nullptr;
}

const Field* Library::field(const QString& key) const
{
    for (const Field& f : fields)
        if (f.key == key) return &f;
    return nullptr;
}

bool load(const QByteArray& json, Library& lib, QString* why)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (!doc.isObject()) {
        if (why) *why = err.errorString();
        return false;
    }
    lib = Library();
    for (const QJsonValue& v : doc.object().value(QStringLiteral("fields")).toArray()) {
        const QJsonObject o = v.toObject();
        Field f;
        f.key = o.value(QStringLiteral("key")).toString();
        f.label = {o.value(QStringLiteral("zh")).toString(), o.value(QStringLiteral("en")).toString()};
        for (const QJsonValue& opt : o.value(QStringLiteral("options")).toArray()) f.options.push_back(wordsOf(opt));
        lib.fields.push_back(f);
    }
    for (const QJsonValue& v : doc.object().value(QStringLiteral("templates")).toArray()) lib.templates.push_back(templateOf(v.toObject(), lib.fields));
    return !lib.templates.isEmpty();
}

int loadMine(const QString& folder, Library& lib)
{
    int n = 0;
    const QDir dir(folder);
    for (const QString& name : dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
        QFile f(dir.filePath(name));
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject()) continue;
        Template t = templateOf(doc.object(), lib.fields);
        if (t.id.isEmpty() || t.prompt.en.isEmpty()) continue;
        t.mine = true;
        t.file = f.fileName();
        // Saved again under the same name: the newer one in place of the older.
        bool replaced = false;
        for (Template& old : lib.templates)
            if (old.id == t.id) old = t, replaced = true;
        if (!replaced) lib.templates.push_back(t);
        ++n;
    }
    return n;
}

QString fill(const Template& t, const Library& lib, const QMap<QString, Words>& values, bool zh)
{
    QString s = t.prompt.in(zh);
    static const QRegularExpression blank(QStringLiteral("\\{([a-z]+)\\}"));
    // A part in [ ] round a blank: left out when the blank is left empty, else kept without its brackets.
    static const QRegularExpression part(QStringLiteral("\\[([^\\[\\]{}]*\\{([a-z]+)\\}[^\\[\\]{}]*)\\]"));
    {
        QString kept;
        qsizetype from = 0;
        for (auto it = part.globalMatch(s); it.hasNext();) {
            const auto m = it.next();
            const Words w = values.value(m.captured(2), t.values.value(m.captured(2)));
            kept += s.mid(from, m.capturedStart() - from);
            if (!w.zh.trimmed().isEmpty() || !w.en.trimmed().isEmpty()) kept += m.captured(1);
            from = m.capturedEnd();
        }
        s = kept + s.mid(from);
    }
    QString out;
    qsizetype last = 0;
    for (auto it = blank.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        const QString key = m.captured(1);
        Words w = values.value(key, t.values.value(key));
        if (w.zh.isEmpty() && w.en.isEmpty())
            if (const Field* f = lib.field(key); f && !f->options.isEmpty()) w = f->options.front();
        QString text = w.in(zh);
        if (text.isEmpty()) text = w.in(!zh);  // own words written in one language only
        out += s.mid(last, m.capturedStart() - last) + text;
        last = m.capturedEnd();
    }
    out = (out + s.mid(last)).simplified();
    if (!out.isEmpty() && out.front().isLower()) out.front() = out.front().toUpper();  // a blank's words may start it
    // What to avoid, as its own paragraph (picture models read it as the negative prompt).
    const QString avoid = t.avoid.in(zh).isEmpty() ? t.avoid.in(!zh) : t.avoid.in(zh);
    if (!avoid.isEmpty()) out += (zh ? QStringLiteral("\n\n避免：") : QStringLiteral("\n\nAvoid: ")) + avoid;  // i18n: as is (both languages given)
    return out;
}

QString saveMine(const QString& folder, Template t, QString* why)
{
    QString name = t.name.zh.isEmpty() ? t.name.en : t.name.zh;
    name = name.trimmed();
    if (name.isEmpty()) {
        if (why) *why = QStringLiteral("no name");
        return {};
    }
    // A file name without the characters a file name cannot have.
    QString fileName = name;
    fileName.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral("_"));
    QDir().mkpath(folder);
    t.id = QStringLiteral("mine.") + fileName;
    QJsonObject values;
    for (auto it = t.values.cbegin(); it != t.values.cend(); ++it) values[it.key()] = toJson(it.value());
    const QJsonObject o{{"id", t.id},
                        {"category", toJson(t.category)},
                        {"name", toJson(t.name)},
                        {"view", toJson(t.view)},
                        {"image", QJsonObject{{"mode", t.mode}, {"background", t.background}, {"ratio", t.ratio}}},
                        {"defaults", values},
                        {"prompt", toJson(t.prompt)},
                        {"avoid", toJson(t.avoid)}};
    const QString path = QDir(folder).filePath(fileName + QStringLiteral(".json"));
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson(QJsonDocument::Indented)) < 0 || !f.commit()) {
        if (why) *why = f.errorString();
        return {};
    }
    return path;
}

}  // namespace airender
