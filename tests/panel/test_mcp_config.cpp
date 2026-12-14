// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// docs/commands/mcp.md (修正 2026-11-19, user: the client may have other MCP servers; do not break them, mind where it
// goes and the braces): DNURBS put into an MCP client's settings text with everything else left exactly as it was.
// Called from the panel tests' main (tests/test_layers_panel.cpp).
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

#include "McpConfig.h"
#include "OldName.h"

#include <QTemporaryDir>

namespace {
int* g_checks = nullptr;
int* g_failed = nullptr;
void check(bool ok, const char* what, int line)
{
    ++*g_checks;
    if (!ok) {
        ++*g_failed;
        std::printf("  FAIL test_mcp_config.cpp line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

const QJsonObject kServer{{"command", "/Applications/Sophicfire.app/Contents/MacOS/Sophicfire"}, {"args", QJsonArray{"--mcp"}}};

QJsonObject read(const QString& t) { return QJsonDocument::fromJson(t.toUtf8()).object(); }

// The old settings plus DNURBS, and nothing else changed.
bool plusDnurbs(const QString& before, const QString& after)
{
    QJsonObject want = read(before);
    QJsonObject servers = want.value(QStringLiteral("mcpServers")).toObject();
    servers[QStringLiteral("dnurbs")] = kServer;
    want[QStringLiteral("mcpServers")] = servers;
    return !QJsonDocument::fromJson(after.toUtf8()).isNull() && read(after) == want;
}

// `after` is `before` with only an insertion (every character of `before` still there, in order, untouched around it).
bool onlyInserted(const QString& before, const QString& after)
{
    qsizetype head = 0;
    while (head < before.size() && before[head] == after[head]) ++head;
    const qsizetype tail = before.size() - head;
    return after.size() > before.size() && after.right(tail) == before.right(tail);
}
}  // namespace

void mcpConfigChecks(int& checks, int& failed)
{
    g_checks = &checks;
    g_failed = &failed;

    // 1. Claude Desktop's usual file, two other servers, a setting after them: DNURBS goes after the last server, with a
    //    comma after it; the rest is untouched, byte for byte.
    const QString usual = QStringLiteral(
        "{\n"
        "  \"mcpServers\": {\n"
        "    \"filesystem\": {\n"
        "      \"command\": \"npx\",\n"
        "      \"args\": [\"-y\", \"@modelcontextprotocol/server-filesystem\", \"/Users/me/Desktop\"]\n"
        "    },\n"
        "    \"blender\": {\n"
        "      \"command\": \"uvx\",\n"
        "      \"args\": [\"blender-mcp\"],\n"
        "      \"env\": {\"PORT\": \"9876\"}\n"
        "    }\n"
        "  },\n"
        "  \"globalShortcut\": \"Alt+Space\"\n"
        "}\n");
    auto out = mcpConfigWith(usual, QStringLiteral("dnurbs"), kServer);
    CHECK(out && plusDnurbs(usual, *out) && onlyInserted(usual, *out));
    CHECK(out && out->contains(QStringLiteral("\"blender-mcp\"],\n      \"env\": {\"PORT\": \"9876\"}\n    },\n    \"dnurbs\": {\n")));
    // Indented as the file (two spaces a step), "command" first, the list on one line.
    CHECK(out && out->contains(QStringLiteral("    \"dnurbs\": {\n      \"command\": \"/Applications/Sophicfire.app/Contents/MacOS/Sophicfire\",\n      \"args\": [\"--mcp\"]\n    }\n  },")));
    CHECK(out && out->endsWith(QStringLiteral("  },\n  \"globalShortcut\": \"Alt+Space\"\n}\n")));

    // 2. Run again: DNURBS is there already, only its value replaced (a new path); still one "dnurbs".
    QJsonObject moved = kServer;
    moved[QStringLiteral("command")] = QStringLiteral("/Other/DNURBS");
    auto again = out ? mcpConfigWith(*out, QStringLiteral("dnurbs"), moved) : std::nullopt;
    CHECK(again && read(*again).value(QStringLiteral("mcpServers")).toObject().value(QStringLiteral("dnurbs")).toObject() == moved);
    CHECK(again && again->count(QStringLiteral("\"dnurbs\"")) == 1 && read(*again).value(QStringLiteral("mcpServers")).toObject().size() == 3);

    // 3. Braces, brackets and quotes inside strings are not the file's own.
    const QString tricky = QStringLiteral(
        "{\n  \"mcpServers\": {\n    \"weird\": {\"command\": \"sh\", \"args\": [\"-c\", \"echo '}' \\\"{\\\" ]\"]}\n  }\n}");
    out = mcpConfigWith(tricky, QStringLiteral("dnurbs"), kServer);
    CHECK(out && plusDnurbs(tricky, *out) && onlyInserted(tricky, *out));

    // 4. No "mcpServers" yet (other settings only): added at the end of the outermost object.
    const QString noServers = QStringLiteral("{\n  \"globalShortcut\": \"Alt+Space\",\n  \"theme\": \"dark\"\n}\n");
    out = mcpConfigWith(noServers, QStringLiteral("dnurbs"), kServer);
    CHECK(out && plusDnurbs(noServers, *out) && onlyInserted(noServers, *out));
    CHECK(out && out->contains(QStringLiteral("\"theme\": \"dark\",\n  \"mcpServers\": {\n    \"dnurbs\": {")));

    // 5. An empty "mcpServers", an empty object, an empty file.
    for (const QString& t : {QStringLiteral("{\n  \"mcpServers\": {}\n}"), QStringLiteral("{}"), QStringLiteral("")}) {
        out = mcpConfigWith(t, QStringLiteral("dnurbs"), kServer);
        CHECK(out && plusDnurbs(t.isEmpty() ? QStringLiteral("{}") : t, *out));
    }

    // 6. Four spaces, tabs, all on one line.
    for (const QString& t : {QStringLiteral("{\n    \"mcpServers\": {\n        \"a\": {\"command\": \"x\"}\n    }\n}"),
                             QStringLiteral("{\n\t\"mcpServers\": {\n\t\t\"a\": {\"command\": \"x\"}\n\t}\n}"),
                             QStringLiteral("{\"mcpServers\": {\"a\": {\"command\": \"x\"}}, \"b\": [1, 2.5e3, true, null]}")}) {
        out = mcpConfigWith(t, QStringLiteral("dnurbs"), kServer);
        CHECK(out && plusDnurbs(t, *out) && onlyInserted(t, *out));
    }
    out = mcpConfigWith(QStringLiteral("{\n\t\"mcpServers\": {\n\t\t\"a\": {\"command\": \"x\"}\n\t}\n}"), QStringLiteral("dnurbs"), kServer);
    CHECK(out && out->contains(QStringLiteral("\n\t\t\"dnurbs\": {\n\t\t\t\"command\"")));  // tabs kept

    // 7. Not touched: not JSON (comments, a trailing comma), not an object, "mcpServers" not an object.
    QString why;
    for (const QString& t : {QStringLiteral("{\n  // mine\n  \"mcpServers\": {}\n}"), QStringLiteral("{\"mcpServers\": {\"a\": {},}}"),
                             QStringLiteral("[1, 2]"), QStringLiteral("{\"mcpServers\": [1]}"), QStringLiteral("{ \"mcpServers\": { broken")}) {
        why.clear();
        CHECK(!mcpConfigWith(t, QStringLiteral("dnurbs"), kServer, &why) && !why.isEmpty());
    }

    // 8. Batch 26A (docs/commands/mcp_knowledge.md, row 10): the object details, faces and edges only read, so a client with
    // Read Only permission may ask for them; running commands and selecting may not.
    for (const char* c : {"scene", "object", "faces", "edges", "state", "history"}) CHECK(mcpReadOnlyRequest(QString::fromLatin1(c)));
    for (const char* c : {"run", "type", "key", "select", "click", "nodes"}) CHECK(!mcpReadOnlyRequest(QString::fromLatin1(c)));

    // 9. Renamed from DNURBS (2026-11-24, src/OldName.h): the first start under the new name copies the old settings and
    // data folder along, once; the old ones stay; sockets are not copied; the old DNURBS subfolder becomes Sophicfire.
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    {
        QSettings old(tmp.filePath(QStringLiteral("old.ini")), QSettings::IniFormat);
        old.setValue(QStringLiteral("window/geometry"), QStringLiteral("g"));
        old.setValue(QStringLiteral("modeling/kernel"), QStringLiteral("DNURBS"));
        QSettings now(tmp.filePath(QStringLiteral("new.ini")), QSettings::IniFormat);
        CHECK(dn::takeOldSettings(old, now) == 2);
        CHECK(now.value(QStringLiteral("window/geometry")).toString() == QStringLiteral("g"));
        now.setValue(QStringLiteral("window/geometry"), QStringLiteral("changed"));
        CHECK(dn::takeOldSettings(old, now) == 0);  // once only
        CHECK(now.value(QStringLiteral("window/geometry")).toString() == QStringLiteral("changed"));
        CHECK(old.value(QStringLiteral("window/geometry")).toString() == QStringLiteral("g"));  // the old ones stay
        QSettings own(tmp.filePath(QStringLiteral("own.ini")), QSettings::IniFormat);
        own.setValue(QStringLiteral("a"), 1);
        CHECK(dn::takeOldSettings(old, own) == 0 && !own.contains(QStringLiteral("window/geometry")));  // has its own
    }
    {
        const QString from = tmp.filePath(QStringLiteral("DNURBS")), to = tmp.filePath(QStringLiteral("Sophicfire"));
        QDir().mkpath(from + QStringLiteral("/DNURBS/plugins"));
        QDir().mkpath(from + QStringLiteral("/tiles"));
        auto put = [](const QString& f) { QFile o(f); return o.open(QIODevice::WriteOnly) && o.write("x") == 1; };
        CHECK(put(from + QStringLiteral("/DNURBS/plugins/p.json")) && put(from + QStringLiteral("/DNURBS/mcp_input.log")));
        CHECK(put(from + QStringLiteral("/tiles/t.obj")) && put(from + QStringLiteral("/control.sock")));
        CHECK(dn::takeOldFolder(from, to) == 3);
        CHECK(QFile::exists(to + QStringLiteral("/Sophicfire/plugins/p.json")) && QFile::exists(to + QStringLiteral("/Sophicfire/mcp_input.log")));
        CHECK(QFile::exists(to + QStringLiteral("/tiles/t.obj")) && !QFile::exists(to + QStringLiteral("/control.sock")));
        CHECK(QFile::exists(from + QStringLiteral("/DNURBS/plugins/p.json")));  // copied, not moved
        CHECK(dn::takeOldFolder(from, to) == 0);  // the new folder is there: nothing again
    }
}
