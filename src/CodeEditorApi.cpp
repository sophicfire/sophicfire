// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40A (docs/commands/batch40_plan.md): what the code box offers after "dn.": run_code's dn as describe_script_api
// gives it (code/CodeApi.h's list, the one documentation of the library), one entry per function named in a form. For
// JavaScript the names and forms are as written; for Python (the script node's dn) the names are snake_case and the
// options object is keywords, as the Python dn takes them (dn.surfaceAt(s, u, v, {normalized, face}) ->
// dn.surface_at(s, u, v, normalized=..., face=...)), plus dn.map, Python's own.
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

#include "CodeEditor.h"
#include "code/CodeApi.h"

namespace {

QString snake(const QString& name)
{
    QString out;
    for (int i = 0; i < name.size(); ++i) {
        const QChar c = name[i];
        if (c.isUpper() && i > 0 && name[i - 1] != u'.') out += u'_';
        out += c.toLower();
    }
    return out;
}

// "(curve, t, {normalized})" -> "(curve, t, normalized=...)"; lists [x, y, z] -> (x, y, z).
QString pythonArgs(QString a)
{
    static const QRegularExpression options(QStringLiteral("\\{([^{}]*)\\}"));
    for (QRegularExpressionMatch m = options.match(a); m.hasMatch(); m = options.match(a)) {
        QStringList kw;
        for (QString k : m.captured(1).split(u',', Qt::SkipEmptyParts)) {
            k = k.trimmed();
            if (k == QStringLiteral("...")) continue;
            const QString first = k.section(u' ', 0, 0);
            kw << snake(first) + QStringLiteral("=...");
        }
        a.replace(m.capturedStart(), m.capturedLength(), kw.join(QStringLiteral(", ")));
    }
    a.replace(u'[', u'(').replace(u']', u')');
    return a;
}

QList<CodeEditor::ApiEntry> entries(CodeEditor::Language language)
{
    const bool py = language == CodeEditor::Language::Python;
    QList<CodeEditor::ApiEntry> out;
    QSet<QString> seen;
    // dn.name(args) in a form; a name listed without its arguments (dn.hide) too.
    // "dn.arch.levels/walls/room(...)": one entry for each name of the list.
    static const QRegularExpression call(
        QStringLiteral("dn\\.([A-Za-z_][\\w]*(?:\\.[A-Za-z_]\\w*)?)((?:/[A-Za-z_]\\w*)*)(\\((?:[^()]|\\([^()]*\\))*\\))?"));
    for (const dn::code::ApiFunction& f : dn::code::apiFunctions()) {
        const QString form = QString::fromUtf8(f.signature);
        for (auto it = call.globalMatch(form); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            QStringList names{m.captured(1)};
            const QString prefix = m.captured(1).contains(u'.') ? m.captured(1).section(u'.', 0, 0) + u'.' : QString();
            for (const QString& more : m.captured(2).split(u'/', Qt::SkipEmptyParts)) names << prefix + more;
            const QString args = m.captured(3).isEmpty() ? QStringLiteral("(...)") : m.captured(3);
            for (const QString& js : names) {
                const QString name = py ? snake(js) : js;
                if (seen.contains(name)) continue;
                seen.insert(name);
                out.append({name, QStringLiteral("dn.") + name + (py ? pythonArgs(args) : args), QString::fromUtf8(f.summary)});
            }
        }
    }
    if (py)
        out.append({QStringLiteral("map"), QStringLiteral("dn.map(name, items, option=...)"),
                    QStringLiteral("Python: dn.<name> once for each item of the list (a tuple is its arguments), all in one call: "
                                   "dn.map(\"circle\", [((0, 0, 0), 1), ((5, 0, 0), 2)]).")});
    std::sort(out.begin(), out.end(), [](const CodeEditor::ApiEntry& a, const CodeEditor::ApiEntry& b) { return a.name < b.name; });
    return out;
}

[[maybe_unused]] const bool kApiHandedIn = [] {
    CodeEditor::setApiSource(&entries);
    return true;
}();

}  // namespace
