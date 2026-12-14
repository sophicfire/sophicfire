// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66G: intent op=jewelry (McpIntentJewelry.h).
#include "McpIntentJewelry.h"

#include <QJsonDocument>
#include <QRegularExpression>

#include "core/JewelryIntent.h"

namespace dnmcp::jewelry {

namespace {

namespace ji = dn::jewelry::intent;

QJsonObject prop(const char* type, const QString& d) { return {{"type", type}, {"description", d}}; }

QJsonObject textResult(const QString& t, bool error = false)
{
    return {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", t}}}}, {"isError", error}};
}

const QStringList& args()
{
    static const QStringList a = {QStringLiteral("say"),   QStringLiteral("type"),      QStringLiteral("style"), QStringLiteral("carat"),
                                  QStringLiteral("centre"), QStringLiteral("cut"),      QStringLiteral("metal"), QStringLiteral("ring_size"),
                                  QStringLiteral("process")};
    return a;
}

QString textOf(const QJsonObject& r)
{
    QStringList t;
    for (const auto& v : r.value(QStringLiteral("content")).toArray()) t << v.toObject().value(QStringLiteral("text")).toString();
    return t.join(QLatin1Char('\n'));
}

}  // namespace

const char* const kInstructions =
    "\n\nJewelry in one sentence (card 66G): intent op=jewelry say=\"an Art Deco three-stone ring, 1 ct centre, platinum\" (or "
    "\"装饰艺术风格的三石戒，主石 1 克拉，铂金\") reads the kind of piece (26 types: solitaire, halo, three-stone, eternity, signet, "
    "pendants, studs, hoops, drops, bangles, cuffs, a brooch, a collar ...), the style (35 styles: periods, modern, designers as "
    "principles, crafts, Chinese and world traditions; describe_style kind=jewelry lists them), the centre stone (carats or mm, "
    "its cut), the metal and a ring size; builds it with JewelryPiece and runs check jewelry_ready on it, all one undo step. The "
    "answer says what was built, what was heard, what was assumed and whether it can be made (cast; a hand-fabricated style such "
    "as filigree is checked for hand work). type=, style=, carat=, metal=, ring_size= given by name win over the sentence. "
    "get_guide topic=jewelry gives the method, including working back from pictures of a piece.";

QStringList opNames() { return {QStringLiteral("jewelry")}; }

QJsonObject intentProperties()
{
    return QJsonObject{
        {"say", prop("string", QStringLiteral("jewelry (and mass): the sentence, Chinese or English: \"an Art Deco three-stone ring, 1 ct centre, platinum\", "
                                              "\"花丝耳钉，18K 黄金\"."))},
        {"type", prop("string", QStringLiteral("jewelry: the kind of piece by id or name (solitaire, three-stone, halo, stud, bangle ...; JewelryPiece List); "
                                               "wins over the sentence."))},
        {"carat", prop("number", QStringLiteral("jewelry: the centre stone's weight in carats (its width worked out for its cut)."))},
        {"centre", prop("number", QStringLiteral("jewelry: the centre stone's width in mm (instead of carat)."))},
        {"cut", prop("string", QStringLiteral("jewelry: the centre's cut (Round, Oval, Pear, Cushion, Emerald, Princess ...)."))},
        {"metal", prop("string", QStringLiteral("jewelry: the metal (18KY, 18KW, 18KR, 14KY, Pt950, Ag925 ...)."))},
        {"ring_size", prop("string", QStringLiteral("jewelry: a ring size, standard:size (US:7, EU:54, UK:N, HK:14, CN:13)."))},
    };
}

QJsonArray opsDescribed()
{
    const QJsonObject example{{"op", "jewelry"}, {"say", "an Art Deco three-stone ring, 1 ct centre, platinum"}};
    return {QJsonObject{{"op", "jewelry"},
                        {"arguments", QJsonArray::fromStringList(args())},
                        {"what", QStringLiteral("One sentence makes one piece: reads the type, style, centre stone (carats or mm), metal and ring size "
                                                "(Chinese or English), builds it with JewelryPiece, runs check jewelry_ready on it, and answers what was "
                                                "built, heard and assumed and whether it can be made; one undo step.")},
                        {"example", QJsonObject{{"arguments", example},
                                                {"what_it_does", QStringLiteral("A three-stone ring in the Art Deco style (stepped plates, calibre lines), a 1 ct "
                                                                                "round centre (6.3 mm by batch 18's proportions), platinum, US 7 (assumed), checked for casting.")}}}}};
}

QString argumentsError(const QJsonObject& a)
{
    if (a.value(QStringLiteral("op")).toString() != u"jewelry") return QStringLiteral("error: intent has no op '%1'. Nothing was done.").arg(a.value(QStringLiteral("op")).toString());
    QStringList unknown;
    for (auto it = a.begin(); it != a.end(); ++it)
        if (it.key() != u"op" && it.key() != u"dry_run" && !args().contains(it.key())) unknown << it.key();
    if (!unknown.isEmpty())
        return QStringLiteral("error: intent op=jewelry does not know %1 (its arguments: %2, dry_run). Nothing was done.")
            .arg(unknown.join(QStringLiteral(", ")), args().join(QStringLiteral(", ")));
    if (a.value(QStringLiteral("say")).toString().trimmed().isEmpty() && a.value(QStringLiteral("type")).toString().isEmpty() &&
        a.value(QStringLiteral("style")).toString().isEmpty())
        return QStringLiteral("error: intent op=jewelry needs say=\"<the piece in one sentence>\" (or type= / style=). Nothing was done.");
    return {};
}

QJsonObject call(const IntentHost& host, const QJsonObject& a)
{
    if (const QString why = argumentsError(a); !why.isEmpty()) return textResult(why, true);
    ji::Given given;
    given.type = a.value(QStringLiteral("type")).toString().toStdString();
    given.style = a.value(QStringLiteral("style")).toString().toStdString();
    given.metal = a.value(QStringLiteral("metal")).toString().toStdString();
    given.ringSize = a.value(QStringLiteral("ring_size")).toString().toStdString();
    given.cut = a.value(QStringLiteral("cut")).toString().toStdString();
    given.carat = a.value(QStringLiteral("carat")).toDouble(0);
    given.centre = a.value(QStringLiteral("centre")).toDouble(0);
    const ji::Parsed p = ji::parse(a.value(QStringLiteral("say")).toString().toStdString(), given);
    if (!p.ok()) return textResult(QStringLiteral("error: intent jewelry: %1. Nothing was done.").arg(QString::fromStdString(p.why)), true);
    const QString line = QString::fromStdString(p.command());
    const bool dry = a.value(QStringLiteral("dry_run")).toBool(false);
    const QJsonObject begun = host.ask({{"cmd", "plan"}, {"action", "begin"}, {"mode", dry ? "dry_run" : "run"}, {"steps", 0},
                                        {"summary", QString()}, {"label", QStringLiteral("intent jewelry")}});
    if (!begun.value(QStringLiteral("ok")).toBool()) return textResult(begun.value(QStringLiteral("error")).toString(QStringLiteral("refused")), true);
    // Build.
    const QJsonObject r = host.call(QStringLiteral("run_command"), {{"command", line}});
    const QString built = textOf(r);
    QJsonArray ids;
    static const QRegularExpression newRe(QStringLiteral("^new: id (\\d+)"));
    for (const QString& l : built.split(QLatin1Char('\n')))
        if (auto m = newRe.match(l); m.hasMatch()) ids.append(m.captured(1).toLongLong());
    QString error;
    if (r.value(QStringLiteral("isError")).toBool() || built.startsWith(QStringLiteral("error:"))) error = built.section(QLatin1Char('\n'), 0, 0);
    else if (ids.isEmpty()) error = QStringLiteral("JewelryPiece made nothing (%1)").arg(built.section(QLatin1Char('\n'), 0, 1));
    // Check it.
    QString ready, readyLines;
    bool canMake = false;
    if (error.isEmpty()) {
        QJsonObject q{{"cmd", "check"}, {"ids", ids}, {"checks", QJsonArray{"jewelry_ready"}}};
        if (a.contains(QStringLiteral("process"))) q["process"] = a.value(QStringLiteral("process"));
        const QJsonObject c = host.ask(q);
        if (!c.value(QStringLiteral("ok")).toBool()) {
            ready = QStringLiteral("check jewelry_ready: %1").arg(c.value(QStringLiteral("error")).toString(QStringLiteral("no answer")));
        } else {
            int listed = 0;
            for (const auto& v : c.value(QStringLiteral("results")).toArray()) {
                const QJsonObject row = v.toObject();
                if (row.value(QStringLiteral("check")).toString() != u"jewelry_ready") continue;
                if (row.value(QStringLiteral("item")).toString() == u"piece") {
                    canMake = row.value(QStringLiteral("ready")).toBool();
                    ready = row.value(QStringLiteral("summary")).toString();
                    continue;
                }
                const QString level = row.value(QStringLiteral("level")).toString();
                if ((level == u"fail" || level == u"warn") && listed++ < 5)
                    readyLines += QStringLiteral("\n  [%1] %2: %3").arg(level, row.value(QStringLiteral("item")).toString(), row.value(QStringLiteral("summary")).toString());
            }
        }
    }
    const bool keep = error.isEmpty() && !dry;
    const QJsonObject ended = host.ask({{"cmd", "plan"}, {"action", "end"}, {"keep", keep}, {"steps", 1}, {"summary", QStringLiteral("JewelryPiece")},
                                        {"note", error.isEmpty() ? QString() : QStringLiteral("intent jewelry failed: %1").arg(error)}});
    QStringList out;
    if (!error.isEmpty()) {
        out << QStringLiteral("error: intent jewelry failed: %1").arg(error)
            << (dry ? QStringLiteral("(dry run) The model is as it was.") : QStringLiteral("Taken back: the model is as it was before the intent (nothing to undo)."));
    } else if (dry) {
        out << QStringLiteral("dry run: intent jewelry made it on a copy; the model, the window and the undo history are as they were.");
    } else {
        out << QStringLiteral("intent jewelry done as one undo step (%1); undo once takes it all back.")
                   .arg(ended.value(QStringLiteral("undo")).toString(QStringLiteral("[AI] intent jewelry")));
    }
    out << QString::fromStdString(p.summary());
    QStringList heard;
    for (const auto& h : p.heard) heard << QString::fromStdString(h);
    if (!heard.isEmpty()) out << QStringLiteral("heard: ") + heard.join(QStringLiteral("; "));
    if (error.isEmpty()) {
        out << QStringLiteral("can it be made: %1 - %2").arg(canMake ? QStringLiteral("yes") : QStringLiteral("not yet"), ready) + readyLines;
        QStringList idText;
        for (const auto& v : ids) idText << QString::number(v.toInteger());
        out << QStringLiteral("objects: %1 new (ids %2)").arg(ids.size()).arg(idText.size() > 8 ? idText.first() + QStringLiteral(" .. ") + idText.last() : idText.join(QStringLiteral(", ")));
        out << QStringLiteral("JewelryPiece said: ") + built.section(QLatin1Char('\n'), 0, 0);
    }
    out << QStringLiteral("command (the same line by hand): run_command \"%1\"").arg(line);
    out << QStringLiteral("then: screenshot to look at it; check ids=[...] process=resin_print for another way of making it; JewelryPiece Edit to change values.");
    return textResult(out.join(QLatin1Char('\n')), !error.isEmpty());
}

}  // namespace dnmcp::jewelry
