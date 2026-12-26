// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "McpConfig.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>

namespace {

// Where the JSON value starting at `i` (after spaces) ends (one past it); -1 when it is not well formed. Strings with
// their escapes, nested objects and arrays, and plain words and numbers are stepped over as a whole, so a brace or a
// quote inside a string is never taken for the file's own.
qsizetype skipSpace(const QString& t, qsizetype i)
{
    while (i < t.size() && t[i].isSpace()) ++i;
    return i;
}

qsizetype valueEnd(const QString& t, qsizetype i)
{
    i = skipSpace(t, i);
    if (i >= t.size()) return -1;
    const QChar c = t[i];
    if (c == u'"') {
        for (++i; i < t.size(); ++i) {
            if (t[i] == u'\\') ++i;  // the escaped character, whatever it is
            else if (t[i] == u'"') return i + 1;
        }
        return -1;
    }
    if (c == u'{' || c == u'[') {
        const QChar close = c == u'{' ? u'}' : u']';
        i = skipSpace(t, i + 1);
        if (i < t.size() && t[i] == close) return i + 1;
        for (;;) {
            if (c == u'{') {  // a key and its colon
                i = valueEnd(t, i);
                if (i < 0) return -1;
                i = skipSpace(t, i);
                if (i >= t.size() || t[i] != u':') return -1;
                ++i;
            }
            i = valueEnd(t, i);
            if (i < 0) return -1;
            i = skipSpace(t, i);
            if (i >= t.size()) return -1;
            if (t[i] == close) return i + 1;
            if (t[i] != u',') return -1;
            ++i;
        }
    }
    while (i < t.size() && !t[i].isSpace() && t[i] != u',' && t[i] != u'}' && t[i] != u']') ++i;  // a number, true, false, null
    return i;
}

// The members of the object whose "{" is at `open`: each key's text (unquoted as written, escapes left), where its value
// starts and ends, and where the closing "}" is.
struct Member {
    QString key;
    qsizetype valueStart = 0, valueEnd = 0;
};
bool membersOf(const QString& t, qsizetype open, std::vector<Member>& out, qsizetype& close)
{
    qsizetype i = skipSpace(t, open + 1);
    if (i < t.size() && t[i] == u'}') {
        close = i;
        return true;
    }
    for (;;) {
        i = skipSpace(t, i);
        const qsizetype keyEnd = valueEnd(t, i);
        if (keyEnd < 0 || t[i] != u'"') return false;
        Member m;
        m.key = t.mid(i + 1, keyEnd - i - 2);
        i = skipSpace(t, keyEnd);
        if (i >= t.size() || t[i] != u':') return false;
        m.valueStart = skipSpace(t, i + 1);
        m.valueEnd = valueEnd(t, m.valueStart);
        if (m.valueEnd < 0) return false;
        out.push_back(m);
        i = skipSpace(t, m.valueEnd);
        if (i >= t.size()) return false;
        if (t[i] == u'}') {
            close = i;
            return true;
        }
        if (t[i] != u',') return false;
        ++i;
    }
}

// The spaces at the start of the line `at` is on.
QString indentAt(const QString& t, qsizetype at)
{
    qsizetype start = at;
    while (start > 0 && t[start - 1] != u'\n') --start;
    qsizetype end = start;
    while (end < t.size() && (t[end] == u' ' || t[end] == u'\t')) ++end;
    return t.mid(start, end - start);
}

// `value` written as JSON the way such files usually are: one member a line ("command" first, then "args", "env"),
// each member's value on that line (`["--mcp"]`), the closing brace at `indent`.
QString written(const QJsonObject& value, const QString& indent, const QString& step)
{
    QStringList keys;
    for (const char* k : {"command", "args", "env"})
        if (value.contains(QLatin1String(k))) keys << QLatin1String(k);
    for (const QString& k : value.keys())
        if (!keys.contains(k)) keys << k;
    QStringList lines;
    for (const QString& k : keys) {
        const QJsonValue v = value.value(k);
        QString text;
        if (v.isObject()) text = QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
        else if (v.isArray()) text = QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
        else text = QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
        text.replace(QStringLiteral("\",\""), QStringLiteral("\", \""));  // ["a", "b"], as people write lists
        lines << indent + step + QString::fromUtf8(QJsonDocument(QJsonArray{k}).toJson(QJsonDocument::Compact)).mid(1).chopped(1) + QStringLiteral(": ") + text;
    }
    return QStringLiteral("{\n") + lines.join(QStringLiteral(",\n")) + QStringLiteral("\n") + indent + QStringLiteral("}");
}

QString quoted(const QString& name) { return QString::fromUtf8(QJsonDocument(QJsonArray{name}).toJson(QJsonDocument::Compact)).mid(1).chopped(1); }

}  // namespace

std::optional<QString> mcpConfigWith(const QString& text, const QString& name, const QJsonObject& server, QString* why)
{
    auto fail = [&](const QString& w) -> std::optional<QString> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (text.trimmed().isEmpty()) {
        QJsonObject servers{{name, server}};
        return QString::fromUtf8(QJsonDocument(QJsonObject{{"mcpServers", servers}}).toJson(QJsonDocument::Indented));
    }
    QJsonParseError err;
    const QJsonDocument before = QJsonDocument::fromJson(text.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !before.isObject()) return fail(QStringLiteral("not a JSON object (%1)").arg(err.errorString()));
    const qsizetype rootOpen = skipSpace(text, 0);
    std::vector<Member> root;
    qsizetype rootClose = -1;
    if (rootOpen >= text.size() || text[rootOpen] != u'{' || !membersOf(text, rootOpen, root, rootClose))
        return fail(QStringLiteral("its braces could not be followed"));

    // The file's own indent step (what its first member is indented by), else two spaces.
    QString step = root.empty() ? QString() : indentAt(text, root.front().valueStart - 1);
    if (root.empty() || step.isEmpty() || !text.mid(rootOpen, root.front().valueStart - rootOpen).contains(QLatin1Char('\n'))) step = QStringLiteral("  ");
    const bool multiline = text.mid(rootOpen, rootClose - rootOpen).contains(QLatin1Char('\n'));

    QString out = text;
    const Member* servers = nullptr;
    for (const Member& m : root)
        if (m.key == u"mcpServers") servers = &m;
    if (servers) {
        if (text[servers->valueStart] != u'{') return fail(QStringLiteral("its \"mcpServers\" is not an object"));
        std::vector<Member> list;
        qsizetype close = -1;
        if (!membersOf(text, servers->valueStart, list, close)) return fail(QStringLiteral("its braces could not be followed"));
        const Member* same = nullptr;
        for (const Member& m : list)
            if (m.key == name) same = &m;
        const QString outer = indentAt(text, servers->valueStart - 1);  // the "mcpServers" line's indent
        const QString inner = list.empty() ? outer + step : indentAt(text, list.back().valueStart - 1);
        if (same) {
            // Only its value replaced.
            out.replace(same->valueStart, same->valueEnd - same->valueStart, written(server, inner, step));
        } else if (list.empty()) {
            out.replace(servers->valueStart, close + 1 - servers->valueStart,
                        multiline ? QStringLiteral("{\n%1%2: %3\n%4}").arg(inner, quoted(name), written(server, inner, step), outer)
                                  : QStringLiteral("{%1: %2}").arg(quoted(name), QString::fromUtf8(QJsonDocument(server).toJson(QJsonDocument::Compact))));
        } else {
            // After the last server: a comma right after its value, then ours on its own line.
            const QString entry = multiline ? QStringLiteral(",\n%1%2: %3").arg(inner, quoted(name), written(server, inner, step))
                                            : QStringLiteral(", %1: %2").arg(quoted(name), QString::fromUtf8(QJsonDocument(server).toJson(QJsonDocument::Compact)));
            out.insert(list.back().valueEnd, entry);
        }
    } else {
        // A new "mcpServers" at the end of the outermost object, indented as its other members.
        const QString inner = root.empty() ? step : indentAt(text, root.back().valueStart - 1);
        const QString block = QStringLiteral("\"mcpServers\": {\n%1%2: %3\n%4}")
                                  .arg(inner + step, quoted(name), written(server, inner + step, step), inner);
        if (root.empty()) out.replace(rootOpen, rootClose + 1 - rootOpen, QStringLiteral("{\n%1%2\n}").arg(inner, block));
        else out.insert(root.back().valueEnd, QStringLiteral(",\n%1%2").arg(inner, block));
    }

    // Read back: the old settings exactly, plus this one server.
    const QJsonDocument after = QJsonDocument::fromJson(out.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !after.isObject()) return fail(QStringLiteral("the changed file would not read back (%1)").arg(err.errorString()));
    QJsonObject want = before.object();
    QJsonObject wantServers = want.value(QStringLiteral("mcpServers")).toObject();
    wantServers[name] = server;
    want[QStringLiteral("mcpServers")] = wantServers;
    if (after.object() != want) return fail(QStringLiteral("the changed file would not be the old settings plus this server"));
    return out;
}

bool mcpReadOnlyRequest(const QString& cmd)
{
    static const QStringList reading = {QStringLiteral("state"),  QStringLiteral("screenshot"), QStringLiteral("history"),
                                        QStringLiteral("scene"),  QStringLiteral("object"),     QStringLiteral("faces"),
                                        QStringLiteral("edges"),  QStringLiteral("vertices"), QStringLiteral("commands"),   QStringLiteral("describe"),   QStringLiteral("markup"),
                                        QStringLiteral("hello"),  QStringLiteral("render_request"), QStringLiteral("check"),
                                        QStringLiteral("features"),  // batch 32B: list_features
                                        QStringLiteral("revision"),  // card 60C: expected_revision's check
                                        QStringLiteral("intent"),    // batch 33A: an intent's calls (each is gated as it runs)
                                        QStringLiteral("find_objects"), QStringLiteral("relations"),  // batch 32C
                                        QStringLiteral("tracery_relations"),  // card 47F: relations / check tracery=
                                        QStringLiteral("spaces"),  // card 72F: relations kind=spaces
                                        QStringLiteral("building"),  // card 35C: read_building
                                        QStringLiteral("component"),  // card 50D: describe_component
                                        QStringLiteral("sculpt_probe"),  // card SCULPT-AI-C: curvature, sections, depth, normals read
                                        QStringLiteral("sculpt_levels"),  // card SCULPT-AI-F: subdivision levels and sculpt layers read
                                        QStringLiteral("sculpt_mask"),  // card SCULPT-AI-G: what is masked
                                        QStringLiteral("sculpt_evaluation"),  // card SCULPT-AI-B: the last SculptEvaluate's report
                                        QStringLiteral("sculpt_report"),  // card SCULPT-AI-A: the last SculptStroke's report (the stroke itself is run_command's)
                                        QStringLiteral("styles"),  // card 49F: own styles listed (style_image without keep: MainWindowMcp.cpp)
                                        QStringLiteral("proportions"), QStringLiteral("overlay"),  // cards 35L-0 / 35L-A
                                        QStringLiteral("logic"),   // card 35L-D: a layered plan noted for the eval, the notes read
                                        QStringLiteral("look")};   // card 39M2a: what is on screen (views, selection, panel, windows)
    return reading.contains(cmd);
}
