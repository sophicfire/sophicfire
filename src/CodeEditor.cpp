// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CodeEditor.h"

#include <QAbstractItemView>
#include <QAction>
#include <QCompleter>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QLabel>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QPainter>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextBlock>

namespace {

bool darkBase(const QWidget* w) { return w->palette().color(QPalette::Base).lightness() < 128; }

// Keywords, built-ins, strings, comments, numbers, decorators, def / class / function names.
class Highlighter : public QSyntaxHighlighter {
public:
    Highlighter(QTextDocument* doc, CodeEditor::Language lang, bool dark) : QSyntaxHighlighter(doc), m_lang(lang)
    {
        auto fmt = [](const QColor& c, bool bold = false, bool italic = false) {
            QTextCharFormat f;
            f.setForeground(c);
            if (bold) f.setFontWeight(QFont::DemiBold);
            f.setFontItalic(italic);
            return f;
        };
        m_keyword = fmt(dark ? QColor(198, 120, 221) : QColor(150, 40, 160), true);
        m_builtin = fmt(dark ? QColor(97, 175, 239) : QColor(30, 100, 190));
        m_string = fmt(dark ? QColor(152, 195, 121) : QColor(40, 130, 40));
        m_comment = fmt(dark ? QColor(120, 128, 140) : QColor(130, 136, 146), false, true);
        m_number = fmt(dark ? QColor(209, 154, 102) : QColor(190, 100, 20));
        m_name = fmt(dark ? QColor(229, 192, 123) : QColor(160, 110, 0), true);
        QStringList words, builtins;
        if (lang == CodeEditor::Language::Python) {
            words = {"and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del", "elif", "else", "except",
                     "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or", "pass",
                     "raise", "return", "try", "while", "with", "yield", "None", "True", "False", "self"};
            builtins = {"abs", "all", "any", "bool", "dict", "enumerate", "filter", "float", "int", "isinstance", "len", "list",
                        "map", "max", "min", "print", "range", "reversed", "round", "set", "sorted", "str", "sum", "tuple",
                        "type", "zip", "math", "dn"};
        } else if (lang == CodeEditor::Language::JavaScript) {
            words = {"break", "case", "catch", "class", "const", "continue", "default", "delete", "do", "else", "export", "extends",
                     "finally", "for", "function", "if", "import", "in", "instanceof", "let", "new", "of", "return", "switch",
                     "this", "throw", "try", "typeof", "var", "void", "while", "yield", "null", "undefined", "true", "false"};
            builtins = {"Math", "Array", "Object", "JSON", "Number", "String", "console", "dn", "parseFloat", "parseInt"};
        }
        if (!words.isEmpty()) m_words = QRegularExpression(QStringLiteral("\\b(%1)\\b").arg(words.join(u'|')));
        if (!builtins.isEmpty()) m_builtins = QRegularExpression(QStringLiteral("\\b(%1)\\b").arg(builtins.join(u'|')));
    }

protected:
    void highlightBlock(const QString& text) override
    {
        if (m_lang == CodeEditor::Language::Plain) return;
        const bool py = m_lang == CodeEditor::Language::Python;
        auto apply = [&](const QRegularExpression& re, const QTextCharFormat& f, int group = 0) {
            if (!re.isValid() || re.pattern().isEmpty()) return;
            for (auto it = re.globalMatch(text); it.hasNext();) {
                const auto m = it.next();
                setFormat(int(m.capturedStart(group)), int(m.capturedLength(group)), f);
            }
        };
        apply(m_builtins, m_builtin);
        apply(m_words, m_keyword);
        static const QRegularExpression number(QStringLiteral("\\b(0x[0-9a-fA-F]+|\\d+\\.?\\d*([eE][-+]?\\d+)?|\\.\\d+)\\b"));
        apply(number, m_number);
        static const QRegularExpression pyName(QStringLiteral("\\b(?:def|class)\\s+([A-Za-z_]\\w*)"));
        static const QRegularExpression jsName(QStringLiteral("\\b(?:function|class)\\s+([A-Za-z_$][\\w$]*)"));
        apply(py ? pyName : jsName, m_name, 1);
        if (py) {
            static const QRegularExpression deco(QStringLiteral("^\\s*@[\\w.]+"));
            apply(deco, m_name);
        }
        // Strings and comments last, walking the line, so a '#' in a string is not a comment.
        const QString longQuote = py ? QStringLiteral("\"\"\"") : QStringLiteral("*/");
        int i = 0;
        setCurrentBlockState(0);
        if (previousBlockState() == 1) {  // inside a """ string (Python) or a /* comment (JavaScript)
            const int end = text.indexOf(longQuote);
            const int stop = end < 0 ? int(text.size()) : end + int(longQuote.size());
            setFormat(0, stop, py ? m_string : m_comment);
            if (end < 0) {
                setCurrentBlockState(1);
                return;
            }
            i = stop;
        }
        while (i < text.size()) {
            const QChar c = text[i];
            if ((py && c == u'#') || (!py && text.mid(i, 2) == u"//")) {
                setFormat(i, int(text.size()) - i, m_comment);
                return;
            }
            const QString open = py ? QStringLiteral("\"\"\"") : QStringLiteral("/*");
            if (text.mid(i, 3).startsWith(open)) {
                const int end = text.indexOf(longQuote, i + int(open.size()));
                const int stop = end < 0 ? int(text.size()) : end + int(longQuote.size());
                setFormat(i, stop - i, py ? m_string : m_comment);
                if (end < 0) {
                    setCurrentBlockState(1);
                    return;
                }
                i = stop;
                continue;
            }
            if (c == u'"' || c == u'\'' || (!py && c == u'`')) {
                int j = i + 1;
                while (j < text.size() && text[j] != c) j += text[j] == u'\\' ? 2 : 1;
                const int stop = std::min(int(text.size()), j + 1);
                setFormat(i, stop - i, m_string);
                i = stop;
                continue;
            }
            ++i;
        }
    }

private:
    CodeEditor::Language m_lang;
    QRegularExpression m_words, m_builtins;
    QTextCharFormat m_keyword, m_builtin, m_string, m_comment, m_number, m_name;
};

class Gutter : public QWidget {
public:
    explicit Gutter(CodeEditor* editor) : QWidget(editor), m_editor(editor) {}
    QSize sizeHint() const override { return {m_editor->gutterWidth(), 0}; }

protected:
    void paintEvent(QPaintEvent* e) override { m_editor->paintGutter(e); }
    void mousePressEvent(QMouseEvent* e) override
    {
        // A click on a number selects that line.
        QTextCursor c = m_editor->cursorForPosition(QPoint(0, int(e->position().y())));
        c.movePosition(QTextCursor::StartOfBlock);
        c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        m_editor->setTextCursor(c);
        m_editor->setFocus();
    }

private:
    CodeEditor* m_editor;
};

}  // namespace

CodeEditor::CodeEditor(QWidget* parent, Language language) : QPlainTextEdit(parent)
{
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSizeF(std::max(12.0, mono.pointSizeF()));
    setFont(mono);
    setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(QLatin1Char(' ')) * 4);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    m_gutter = new Gutter(this);
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutterWidth(); });
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditor::updateGutter);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditor::markLines);
    updateGutterWidth();
    setLanguage(language);
    // Cmd+/ comments the selected lines (or the line) out, or back in.
    auto* comment = new QAction(this);
    comment->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Slash));
    comment->setShortcutContext(Qt::WidgetShortcut);
    addAction(comment);
    connect(comment, &QAction::triggered, this, &CodeEditor::toggleComment);
}

// ---- card 40A: the dn. list -------------------------------------------------------------------------------------------

namespace {
std::function<QList<CodeEditor::ApiEntry>(CodeEditor::Language)>& apiSource()
{
    static std::function<QList<CodeEditor::ApiEntry>(CodeEditor::Language)> s;
    return s;
}
}  // namespace

void CodeEditor::setApiSource(std::function<QList<ApiEntry>(Language)> source) { apiSource() = std::move(source); }

QList<CodeEditor::ApiEntry> CodeEditor::apiEntries(Language language)
{
    if (language == Language::Plain || !apiSource()) return {};
    return apiSource()(language);
}

bool CodeEditor::completionShown() const { return m_completer && m_completer->popup()->isVisible(); }
QString CodeEditor::completionTip() const { return m_tip && m_tip->isVisible() ? m_tip->text() : QString(); }
QStringList CodeEditor::completionNames() const
{
    QStringList out;
    if (!m_completer) return out;
    for (int i = 0; i < m_completer->completionCount(); ++i) {
        m_completer->setCurrentRow(i);
        out << m_completer->currentCompletion();
    }
    return out;
}

void CodeEditor::showTip(const QString& name)
{
    if (!m_tip || !completionShown()) return;
    for (const ApiEntry& e : m_api)
        if (e.name == name) {
            m_tip->setText(QStringLiteral("<b>%1</b><br>%2").arg(e.signature.toHtmlEscaped(), e.summary.toHtmlEscaped()));
            QWidget* popup = m_completer->popup();
            m_tip->adjustSize();
            const QPoint at = popup->mapToGlobal(QPoint(popup->width() + 4, 0));
            m_tip->move(at);
            m_tip->show();
            m_tip->raise();
            return;
        }
    m_tip->hide();
}

// After a key: "dn." and the start of a name before the cursor shows the list of what matches (`force`: Ctrl+Space,
// shown also for nothing typed after "dn."). False when no list is shown.
bool CodeEditor::complete(bool force)
{
    if (m_language == Language::Plain) return false;
    if (m_apiLanguage != m_language || m_api.isEmpty()) {
        m_api = apiEntries(m_language);
        m_apiLanguage = m_language;
        if (!m_apiModel) m_apiModel = new QStandardItemModel(this);
        m_apiModel->clear();
        for (const ApiEntry& e : m_api) {
            auto* item = new QStandardItem(e.name);
            item->setToolTip(e.signature + QStringLiteral("\n") + e.summary);
            m_apiModel->appendRow(item);
        }
        if (!m_completer) {
            m_completer = new QCompleter(m_apiModel, this);
            m_completer->setWidget(this);
            m_completer->setCompletionMode(QCompleter::PopupCompletion);
            m_completer->setCaseSensitivity(Qt::CaseInsensitive);
            m_completer->setModelSorting(QCompleter::UnsortedModel);
            m_completer->setMaxVisibleItems(12);
            connect(m_completer, qOverload<const QString&>(&QCompleter::activated), this, &CodeEditor::insertCompletion);
            connect(m_completer, qOverload<const QString&>(&QCompleter::highlighted), this, &CodeEditor::showTip);
            m_tip = new QLabel(this, Qt::ToolTip);
            m_tip->setWordWrap(true);
            m_tip->setMaximumWidth(460);
            m_tip->setTextFormat(Qt::RichText);
            m_tip->setMargin(6);
        }
    }
    if (m_api.isEmpty()) return false;
    const QString before = textCursor().block().text().left(textCursor().positionInBlock());
    static const QRegularExpression afterDn(QStringLiteral("(?:^|[^\\w.])dn\\.([A-Za-z_][\\w.]*)?$"));
    const QRegularExpressionMatch m = afterDn.match(before);
    auto hide = [this] {
        if (m_completer) m_completer->popup()->hide();
        if (m_tip) m_tip->hide();
        return false;
    };
    if (!m.hasMatch()) return hide();
    const QString prefix = m.captured(1);
    if (prefix.isEmpty() && !force && !before.endsWith(QStringLiteral("dn."))) return hide();
    m_completer->setCompletionPrefix(prefix);
    if (m_completer->completionCount() == 0) return hide();
    // One that is typed out in full already: nothing to offer.
    if (m_completer->completionCount() == 1 && m_completer->currentCompletion() == prefix && !force) return hide();
    QRect r = cursorRect();
    r.setWidth(m_completer->popup()->sizeHintForColumn(0) + m_completer->popup()->verticalScrollBar()->sizeHint().width() + 16);
    m_completer->complete(r);
    m_completer->popup()->setCurrentIndex(m_completer->completionModel()->index(0, 0));
    showTip(m_completer->currentCompletion());
    return true;
}

void CodeEditor::insertCompletion(const QString& name)
{
    if (!m_completer) return;
    QTextCursor c = textCursor();
    const int typed = int(m_completer->completionPrefix().size());
    c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, typed);
    c.insertText(name);
    setTextCursor(c);
    if (m_tip) m_tip->hide();
}

void CodeEditor::setLanguage(Language language)
{
    m_language = language;
    delete m_highlighter;
    m_highlighter = new Highlighter(document(), language, darkBase(this));
    markLines();
}

int CodeEditor::lineOfError(const QString& error)
{
    // Card 77G: the Chinese output's "第 3 行" too (the Script Editor shows its output in the interface's language).
    static const QRegularExpression re(QStringLiteral("\\bline (\\d+)|\u7B2C\\s*(\\d+)\\s*\u884C"));
    int line = 0;
    for (auto it = re.globalMatch(error); it.hasNext();) {  // the last one named
        const auto m = it.next();
        line = (m.captured(1).isEmpty() ? m.captured(2) : m.captured(1)).toInt();
    }
    return line;
}

void CodeEditor::setErrorLine(int line, const QString& message)
{
    if (line == m_errorLine && message == toolTip()) return;
    m_errorLine = line;
    setToolTip(line > 0 ? message : QString());
    markLines();
    m_gutter->update();
}

void CodeEditor::goToLine(int line)
{
    const QTextBlock b = document()->findBlockByNumber(std::max(0, line - 1));
    if (!b.isValid()) return;
    QTextCursor c(b);
    setTextCursor(c);
    centerCursor();
    setFocus();
}

int CodeEditor::gutterWidth() const
{
    int digits = 2;
    for (int n = std::max(1, blockCount()); n >= 10; n /= 10) ++digits;
    return 12 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
}

void CodeEditor::updateGutterWidth() { setViewportMargins(gutterWidth(), 0, 0, 0); }

void CodeEditor::updateGutter(const QRect& rect, int dy)
{
    if (dy) m_gutter->scroll(0, dy);
    else m_gutter->update(0, rect.y(), m_gutter->width(), rect.height());
    if (rect.contains(viewport()->rect())) updateGutterWidth();
}

void CodeEditor::resizeEvent(QResizeEvent* e)
{
    QPlainTextEdit::resizeEvent(e);
    const QRect cr = contentsRect();
    m_gutter->setGeometry(QRect(cr.left(), cr.top(), gutterWidth(), cr.height()));
}

void CodeEditor::paintGutter(QPaintEvent* e)
{
    QPainter p(m_gutter);
    const bool dark = darkBase(this);
    p.fillRect(e->rect(), dark ? QColor(40, 43, 48) : QColor(244, 246, 249));
    QTextBlock block = firstVisibleBlock();
    int number = block.blockNumber();
    int top = int(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + int(blockBoundingRect(block).height());
    const int current = textCursor().blockNumber();
    while (block.isValid() && top <= e->rect().bottom()) {
        if (block.isVisible() && bottom >= e->rect().top()) {
            const bool error = number + 1 == m_errorLine;
            if (error) p.fillRect(QRect(0, top, m_gutter->width(), bottom - top), QColor(220, 60, 60, dark ? 110 : 70));
            p.setPen(error ? QColor(200, 40, 40) : number == current ? (dark ? QColor(220, 224, 230) : QColor(40, 44, 52))
                                                                   : (dark ? QColor(110, 116, 126) : QColor(160, 166, 176)));
            p.drawText(0, top, m_gutter->width() - 6, fontMetrics().height(), Qt::AlignRight, QString::number(number + 1));
        }
        block = block.next();
        top = bottom;
        bottom = top + int(blockBoundingRect(block).height());
        ++number;
    }
}

void CodeEditor::markLines()
{
    QList<QTextEdit::ExtraSelection> marks;
    const bool dark = darkBase(this);
    QTextEdit::ExtraSelection here;
    here.format.setBackground(dark ? QColor(255, 255, 255, 14) : QColor(40, 120, 200, 18));
    here.format.setProperty(QTextFormat::FullWidthSelection, true);
    here.cursor = textCursor();
    here.cursor.clearSelection();
    marks << here;
    if (m_errorLine > 0) {
        const QTextBlock b = document()->findBlockByNumber(m_errorLine - 1);
        if (b.isValid()) {
            QTextEdit::ExtraSelection err;
            err.format.setBackground(QColor(220, 60, 60, dark ? 70 : 40));
            err.format.setProperty(QTextFormat::FullWidthSelection, true);
            err.cursor = QTextCursor(b);
            marks << err;
        }
    }
    setExtraSelections(marks);
    m_gutter->update();
}

void CodeEditor::indentLines(bool in)
{
    QTextCursor c = textCursor();
    const int start = document()->findBlock(c.selectionStart()).blockNumber();
    int end = document()->findBlock(c.selectionEnd()).blockNumber();
    if (c.hasSelection() && end > start && document()->findBlock(c.selectionEnd()).position() == c.selectionEnd()) --end;
    c.beginEditBlock();
    for (int i = start; i <= end; ++i) {
        QTextCursor l(document()->findBlockByNumber(i));
        if (in) l.insertText(indentUnit());
        else {
            const QString t = l.block().text();
            int n = 0;
            while (n < 4 && n < t.size() && t[n] == u' ') ++n;
            if (n == 0 && t.startsWith(u'\t')) n = 1;
            l.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, n);
            l.removeSelectedText();
        }
    }
    c.endEditBlock();
    // Keep the lines selected, whole, so Tab can be pressed again.
    QTextCursor sel(document()->findBlockByNumber(start));
    sel.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, end - start);
    sel.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    if (start != end || textCursor().hasSelection()) setTextCursor(sel);
}

void CodeEditor::toggleComment()
{
    const QString mark = m_language == Language::JavaScript ? QStringLiteral("// ") : QStringLiteral("# ");
    const QString bare = mark.trimmed();
    QTextCursor c = textCursor();
    const int start = document()->findBlock(c.selectionStart()).blockNumber();
    int end = document()->findBlock(c.selectionEnd()).blockNumber();
    if (c.hasSelection() && end > start && document()->findBlock(c.selectionEnd()).position() == c.selectionEnd()) --end;
    bool all = true;
    for (int i = start; i <= end; ++i) {
        const QString t = document()->findBlockByNumber(i).text().trimmed();
        if (!t.isEmpty() && !t.startsWith(bare)) all = false;
    }
    c.beginEditBlock();
    for (int i = start; i <= end; ++i) {
        const QTextBlock b = document()->findBlockByNumber(i);
        const QString t = b.text();
        const int lead = int(t.size() - QString(t).remove(QRegularExpression(QStringLiteral("^\\s+"))).size());
        if (t.trimmed().isEmpty()) continue;
        QTextCursor l(b);
        l.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, lead);
        if (all) {
            const int n = t.mid(lead).startsWith(mark) ? int(mark.size()) : int(bare.size());
            l.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, n);
            l.removeSelectedText();
        } else l.insertText(mark);
    }
    c.endEditBlock();
}

void CodeEditor::keyPressEvent(QKeyEvent* e)
{
    const bool plain = !(e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier));
    // Card 40A: the dn. list takes the keys that choose from it (QCompleter picks on Return / Tab, closes on Escape).
    if (completionShown()) {
        switch (e->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Escape:
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            e->ignore();
            if (m_tip) m_tip->hide();
            return;
        default: break;
        }
    }
    // Ctrl+Space (Cmd+Space is the system's): the list for what is before the cursor.
    if (e->key() == Qt::Key_Space && (e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier))) {
        complete(true);
        return;
    }
    keyPressed(e, plain);
    if (!e->text().isEmpty() || e->key() == Qt::Key_Backspace) complete(false);
}

void CodeEditor::keyPressed(QKeyEvent* e, bool plain)
{
    if (e->key() == Qt::Key_Backtab || (e->key() == Qt::Key_Tab && (e->modifiers() & Qt::ShiftModifier))) {
        indentLines(false);
        return;
    }
    if (e->key() == Qt::Key_Tab && plain) {
        if (textCursor().hasSelection() && textCursor().selectedText().contains(QChar::ParagraphSeparator)) indentLines(true);
        else {
            // Spaces up to the next stop of four.
            const int col = textCursor().positionInBlock();
            insertPlainText(QString(4 - col % 4, u' '));
        }
        return;
    }
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && plain && !(e->modifiers() & Qt::ShiftModifier)) {
        // The new line starts where this one does, one step further after ':' (Python) or an opening bracket.
        const QString line = textCursor().block().text().left(textCursor().positionInBlock());
        QString lead;
        for (QChar ch : line) {
            if (ch != u' ' && ch != u'\t') break;
            lead += ch;
        }
        const QString t = line.trimmed();
        if ((m_language == Language::Python && t.endsWith(u':')) || t.endsWith(u'{') || t.endsWith(u'(') || t.endsWith(u'['))
            lead += indentUnit();
        insertPlainText(QStringLiteral("\n") + lead);
        ensureCursorVisible();
        return;
    }
    if (e->key() == Qt::Key_Backspace && plain && !textCursor().hasSelection()) {
        // In the indent: back to the previous stop of four.
        const QString before = textCursor().block().text().left(textCursor().positionInBlock());
        if (!before.isEmpty() && before.trimmed().isEmpty() && !before.contains(u'\t')) {
            const int n = before.size() % 4 == 0 ? 4 : int(before.size() % 4);
            QTextCursor c = textCursor();
            c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, n);
            c.removeSelectedText();
            return;
        }
    }
    if (e->key() == Qt::Key_BraceRight && plain) {  // a closing brace on a line of its own goes back a step
        const QString before = textCursor().block().text().left(textCursor().positionInBlock());
        if (before.size() >= 4 && before.trimmed().isEmpty() && before.endsWith(indentUnit())) {
            QTextCursor c = textCursor();
            c.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, 4);
            c.removeSelectedText();
        }
    }
    QPlainTextEdit::keyPressEvent(e);
}
