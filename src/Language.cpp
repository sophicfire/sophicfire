// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Language.h"

#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QRegularExpression>
#include <QStringList>
#include <QSettings>
#include <QTranslator>

#include <utility>

#include "core/Tr.h"

namespace {

const char* const kContext = "DNURBS";
const char* const kKey = "General/Language";

// Words translated with a disambiguation (qtrAs) that are also shown plainly, as menu, toolbar or tab labels. When a
// source text has only a disambiguated entry, lrelease stores it without the comment and a plain lookup gets that
// translation (修正 2026-11-24: the Standard toolbar tab showed 推, the sculpt brush's name). Their plain entries, kept in
// the .ts by being listed here; tools/i18n/check_disambiguated.py checks none is missing.
[[maybe_unused]] const char* const kPlainToo[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Standard"), QT_TRANSLATE_NOOP("DNURBS", "Brush"),
    QT_TRANSLATE_NOOP("DNURBS", "Linear"), QT_TRANSLATE_NOOP("DNURBS", "Pull"),
};

QString g_current = QStringLiteral("en");

QString normal(const QString& code)
{
    const QString c = code.trimmed().toLower();
    if (c.startsWith(u"zh") || c == u"chinese" || c == u"中文") return QStringLiteral("zh_CN");  // i18n: as is (each language by its own name)
    if (c.startsWith(u"en") || c == u"english") return QStringLiteral("en");
    return {};
}

// DNURBS's own table: the compiled .ts, then the registry's names.
class DnTranslator : public QTranslator {
public:
    QTranslator compiled;
    QHash<QString, QString> names;

    QString translate(const char* context, const char* source, const char* disambiguation, int n) const override
    {
        if (!context || qstrcmp(context, kContext) != 0) return {};
        QString t = compiled.translate(context, source, disambiguation, n);
        if (t.isEmpty()) t = names.value(QString::fromUtf8(source));
        return t;
    }
    bool isEmpty() const override { return false; }
};

DnTranslator* g_translator = nullptr;

}  // namespace

namespace dn {

QString currentLanguage() { return g_current; }

QString chosenLanguage()
{
    const QString s = normal(QSettings().value(QString::fromLatin1(kKey)).toString());
    return s.isEmpty() ? g_current : s;
}

void chooseLanguage(const QString& code)
{
    const QString c = normal(code);
    if (!c.isEmpty()) QSettings().setValue(QString::fromLatin1(kKey), c);
}

QString languageName(const QString& code) { return normal(code) == u"zh_CN" ? QStringLiteral("中文") : QStringLiteral("English"); }  // i18n: as is (each language by its own name)

void installLanguage(const QString& forced)
{
    QString lang = normal(forced);
    if (lang.isEmpty()) lang = normal(QSettings().value(QString::fromLatin1(kKey)).toString());
    if (lang.isEmpty()) {
        // The first start: the Mac's first preferred language.
        // DNURBS_SYSTEM_LANGUAGE stands in for the Mac's language in checks (a first start on a Chinese system).
        const QString env = qEnvironmentVariable("DNURBS_SYSTEM_LANGUAGE");
        const QStringList ui = env.isEmpty() ? QLocale::system().uiLanguages() : QStringList{env};
        lang = !ui.isEmpty() && ui.first().startsWith(u"zh") ? QStringLiteral("zh_CN") : QStringLiteral("en");
    }
    g_current = lang;

    if (lang != u"en") {
        g_translator = new DnTranslator;
        if (!g_translator->compiled.load(QStringLiteral(":/i18n/dnurbs_%1.qm").arg(lang)))
            qWarning("Sophicfire: no translations for %s", qPrintable(lang));
        QCoreApplication::installTranslator(g_translator);
        // Qt's own words (a file window's buttons, Cancel, OK).
        auto* qt = new QTranslator(QCoreApplication::instance());
        if (qt->load(QStringLiteral("qt_%1").arg(lang), QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
            QCoreApplication::installTranslator(qt);
        else
            delete qt;
        dn::setTranslator([](const char* source) {
            const QString t = g_translator->translate(kContext, source, nullptr, -1);
            return t.toStdString();
        });
    }

    dn::setLanguageStore({[] { return currentLanguage().toStdString(); }, [] { return chosenLanguage().toStdString(); },
                          [](const std::string& code) { chooseLanguage(QString::fromStdString(code)); }});
}

void addTranslations(const QHash<QString, QString>& table)
{
    if (!g_translator) return;
    for (auto it = table.begin(); it != table.end(); ++it)
        if (!it.value().isEmpty()) g_translator->names.insert(it.key(), it.value());
}

// The texts are written with the Mac's keys; elsewhere the same keys by their names there.
QString platformKeys(QString s)
{
#ifndef Q_OS_MACOS
    static const std::pair<QString, QString> names[] = {
        {QStringLiteral(" (or Cmd+Shift)"), QString()}, {QStringLiteral("（或 Cmd+Shift）"), QString()},  // i18n: as is (the same keys twice)
        {QStringLiteral("⌘"), QStringLiteral("Ctrl+")}, {QStringLiteral("⌥"), QStringLiteral("Alt+")},
        {QStringLiteral("⇧"), QStringLiteral("Shift+")}, {QStringLiteral("Cmd+"), QStringLiteral("Ctrl+")},
        {QStringLiteral("+-"), QStringLiteral("+")},
        // Option as a key, only in the phrases that name it ("Option" is also a design option and a command's).
        {QStringLiteral("Option-click"), QStringLiteral("Alt-click")}, {QStringLiteral("Option inverts"), QStringLiteral("Alt inverts")},
        {QStringLiteral("(Option for"), QStringLiteral("(Alt for")}, {QStringLiteral("按住 Option"), QStringLiteral("按住 Alt")},  // i18n: as is
        {QStringLiteral("Option 反向"), QStringLiteral("Alt 反向")},  // i18n: as is
        {QStringLiteral("Shift or Cmd"), QStringLiteral("Shift or Ctrl")}, {QStringLiteral("Shift 或 Cmd"), QStringLiteral("Shift 或 Ctrl")},  // i18n: as is
        {QStringLiteral("Ctrl (Cmd)"), QStringLiteral("Ctrl")}, {QStringLiteral("Ctrl（Cmd）"), QStringLiteral("Ctrl")},  // i18n: as is
    };
    if (!s.contains(u'⌘') && !s.contains(u'⌥') && !s.contains(u'⇧') && !s.contains(u"Cmd") && !s.contains(u"Option")) return s;
    for (const auto& [mac, here] : names) s.replace(mac, here);
#endif
    return s;
}

}  // namespace dn

QString qtr(const char* source) { return dn::platformKeys(QCoreApplication::translate(kContext, source)); }

QString qtrAs(const char* disambiguation, const char* source)
{
    return dn::platformKeys(QCoreApplication::translate(kContext, source, disambiguation));
}

QString qtrTab(const QString& label)
{
    if (label.isEmpty()) return label;
    const QByteArray utf8 = label.toUtf8();
    const QString t = QCoreApplication::translate(kContext, utf8.constData(), "toolbar tab");
    return t != label ? t : qtr(label);
}

QString qtrMenu(const QString& label)
{
    if (label.isEmpty()) return label;
    const QByteArray utf8 = label.toUtf8();
    // Only the .ts's own "menu" entries (the registry's plain names would answer any disambiguated lookup).
    if (g_translator) {
        const QString t = g_translator->compiled.translate(kContext, utf8.constData(), "menu");
        if (!t.isEmpty()) return t;
    }
    return qtr(label);
}

namespace {
QString shownLine(const QString& line)
{
    if (line.isEmpty()) return line;
    static const QRegularExpression command(QStringLiteral("^Command: (.+)$"));
    static const QRegularExpression stoppedOf(QStringLiteral("^ReadCommandFile: stopped at line (\\d+) of (.+?) \\((.*?)\\): (.*)$"));
    static const QRegularExpression stopped(QStringLiteral("^ReadCommandFile: stopped at line (\\d+) \\((.*?)\\): (.*)$"));
    static const QRegularExpression doneRun(QStringLiteral("^ReadCommandFile: done, (\\d+) lines? run$"));
    static const QRegularExpression started(QStringLiteral("^ReadCommandFile: (.+), (\\d+) commands?$"));
    static const QRegularExpression selected(QStringLiteral("^(\\d+) objects? selected\\.$"));
    static const QRegularExpression made(QStringLiteral("^(new|changed|removed): (.*)$"));
    static const QRegularExpression errorLine(QStringLiteral("^error: line (\\d+): (.*)$"));
    static const QRegularExpression error(QStringLiteral("^error: (.*)$"));
    static const QRegularExpression undoStep(QStringLiteral("^done as one undo step \\((.*)\\): undo once takes the whole script back\\.$"));
    static const QRegularExpression counts(QStringLiteral("^objects: (\\d+) new, (\\d+) changed, (\\d+) removed$"));
    static const QRegularExpression calls(QStringLiteral("^\\((\\d+) dn calls, ([0-9.]+) s\\)$"));
    QRegularExpressionMatch m;
    if ((m = command.match(line)).hasMatch()) return qtr("Command: %1", m.captured(1));
    if ((m = stoppedOf.match(line)).hasMatch())
        return QStringLiteral("ReadCommandFile: ") + qtr("stopped at line %1 of %2 (%3): %4", m.captured(1), m.captured(2), m.captured(3), qtr(m.captured(4)));
    if ((m = stopped.match(line)).hasMatch())
        return QStringLiteral("ReadCommandFile: ") + qtr("stopped at line %1 (%2): %3", m.captured(1), m.captured(2), qtr(m.captured(3)));
    if ((m = doneRun.match(line)).hasMatch())
        return QStringLiteral("ReadCommandFile: ") + (m.captured(1) == u"1" ? qtr("done, 1 line run") : qtr("done, %1 lines run", m.captured(1)));
    if ((m = started.match(line)).hasMatch())
        return QStringLiteral("ReadCommandFile: ") + (m.captured(2) == u"1" ? qtr("%1, 1 command", m.captured(1)) : qtr("%1, %2 commands", m.captured(1), m.captured(2)));
    if ((m = selected.match(line)).hasMatch()) return m.captured(1) == u"1" ? qtr("1 object selected.") : qtr("%1 objects selected.", m.captured(1));
    if ((m = made.match(line)).hasMatch()) {
        const QString what = m.captured(1);
        return (what == u"new" ? qtr("new: %1", m.captured(2)) : what == u"changed" ? qtr("changed: %1", m.captured(2)) : qtr("removed: %1", m.captured(2)));
    }
    if ((m = errorLine.match(line)).hasMatch()) return qtr("error: line %1: %2", m.captured(1), m.captured(2));
    if ((m = error.match(line)).hasMatch()) return qtr("error: %1", m.captured(1));
    if ((m = undoStep.match(line)).hasMatch()) return qtr("done as one undo step (%1): undo once takes the whole script back.", m.captured(1));
    if ((m = counts.match(line)).hasMatch()) return qtr("objects: %1 new, %2 changed, %3 removed", m.captured(1), m.captured(2), m.captured(3));
    if ((m = calls.match(line)).hasMatch()) return qtr("(%1 dn calls, %2 s)", m.captured(1), m.captured(2));
    return qtr(line);  // a fixed sentence ("The whole script was taken back ..."), or the line itself
}
}  // namespace

QString qtrShownLines(const QString& text)
{
    if (dn::currentLanguage() == u"en") return text;
    QStringList lines = text.split(QLatin1Char('\n'));
    for (QString& l : lines) l = shownLine(l);
    return lines.join(QLatin1Char('\n'));
}

QString qtr(const QString& source)
{
    if (source.isEmpty()) return source;
    const QByteArray utf8 = source.toUtf8();
    return dn::platformKeys(QCoreApplication::translate(kContext, utf8.constData()));
}
