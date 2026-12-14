// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// AI render (docs/commands/ai_render.md): a clean picture of the active viewport (its own size, a white model or another
// display mode, no grid, axes, gumball or selection highlight; a line drawing and a depth picture if asked) with a
// prompt made from a template, handed to an AI three ways: through MCP (get_render_request), copied, or saved to a folder.
// DNURBS renders nothing itself and holds no API key (2026-11-10, 2026-11-13).

#include "MainWindow.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGridLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "AiRender.h"
#include "Language.h"
#include "ViewportWidget.h"
#include "core/arch/ArchStyle.h"

struct AiRenderJobData {
    QByteArray png, line, depth;  // PNG files' bytes (line and depth empty when not asked for)
    QString zh, en, name;
    QDateTime when;
};

namespace {

bool chinese() { return dn::currentLanguage().startsWith(QStringLiteral("zh")); }

QByteArray pngOf(const QImage& image)
{
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    image.save(&buf, "PNG");
    return png;
}

}  // namespace

QString MainWindow::aiRenderTemplatesFolder() const
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("AI Render Templates"));
}

QString MainWindow::aiRenderOutputRoot() const
{
    const QString own = qEnvironmentVariable("DNURBS_AI_RENDER_DIR");  // my own tests: a scratch folder
    if (!own.isEmpty()) return own;
    return QDir::home().filePath(QStringLiteral("Documents/Sophicfire AI Render"));  // i18n: a folder name, as is
}

void MainWindow::startAiRender()
{
    if (!m_panels) return;
    if (!m_aiRenderPanel) buildAiRenderPanel();
    if (m_panels->currentWidget() != m_aiRenderPanel) m_aiRenderBefore = m_panels->currentIndex();
    m_panels->setCurrentWidget(m_aiRenderPanel);
    if (m_aiRenderRefresh) m_aiRenderRefresh();
    say(qtr("AI Render: choose a template and fill in the blanks; then send the picture and the prompt to the AI, copy them, or save them."));
}

void MainWindow::buildAiRenderPanel()
{
    auto lib = std::make_shared<airender::Library>();
    {
        QFile f(QStringLiteral(":/data/ai_render/templates.json"));
        QString why;
        if (!f.open(QIODevice::ReadOnly) || !airender::load(f.readAll(), *lib, &why)) say(qtr("AI Render: the templates could not be read: %1").arg(why));
    }
    airender::loadMine(aiRenderTemplatesFolder(), *lib);
    const bool zh = chinese();

    auto* scroll = new QScrollArea(m_panels);
    scroll->setObjectName(QStringLiteral("aiRenderPanel"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* panel = new QWidget(scroll);
    scroll->setWidget(panel);
    auto* box = new QVBoxLayout(panel);
    box->setContentsMargins(8, 8, 8, 8);
    box->setSpacing(6);
    auto* title = new QLabel(QStringLiteral("<b>%1</b>").arg(qtr("AI Render")), panel);
    box->addWidget(title);

    // The picture as it will be.
    auto* preview = new QLabel(panel);
    preview->setObjectName(QStringLiteral("aiRenderPreview"));
    preview->setFixedHeight(160);
    preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);  // its picture never widens the panel
    preview->setAlignment(Qt::AlignCenter);
    preview->setStyleSheet(QStringLiteral("QLabel { background: #E8EAED; border: 1px solid #C9CDD2; }"));
    box->addWidget(preview);
    auto* refreshButton = new QPushButton(qtr("Refresh Picture"), panel);
    box->addWidget(refreshButton);

    auto* form = new QGridLayout;
    form->setSpacing(4);
    int row = 0;
    auto addRow = [&](const QString& label, QWidget* w) {
        form->addWidget(new QLabel(label, panel), row, 0);
        form->addWidget(w, row, 1);
        ++row;
    };
    // Template, by category.
    auto* tmpl = new QComboBox(panel);
    tmpl->setObjectName(QStringLiteral("aiRenderTemplate"));
    auto fillTemplates = [lib, tmpl, zh] {
        const QSignalBlocker b(tmpl);
        const QString keep = tmpl->currentData().toString();
        tmpl->clear();
        for (const airender::Template& t : lib->templates)
            tmpl->addItem((t.mine ? (zh ? QStringLiteral("我的") : QStringLiteral("Mine")) : t.category.in(zh)) + QStringLiteral(" · ") + t.name.in(zh), t.id);  // i18n: as is (both languages given)
        const int i = tmpl->findData(keep);
        tmpl->setCurrentIndex(i >= 0 ? i : 0);
    };
    fillTemplates();
    addRow(qtr("Template"), tmpl);
    auto* viewHint = new QLabel(panel);
    viewHint->setWordWrap(true);
    viewHint->setStyleSheet(QStringLiteral("color: #6B7078;"));
    form->addWidget(viewHint, row++, 0, 1, 2);
    // The blanks: their usual choices, or words of one's own.
    QMap<QString, QComboBox*> blanks;
    for (const airender::Field& f : lib->fields) {
        auto* c = new QComboBox(panel);
        c->setObjectName(QStringLiteral("aiRender_") + f.key);
        c->setEditable(true);
        c->setInsertPolicy(QComboBox::NoInsert);
        for (const airender::Words& w : f.options) c->addItem(w.in(zh), QVariant::fromValue(QStringList{w.zh, w.en}));
        c->setMinimumContentsLength(8);
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        // Left empty: not said in the prompt, for the AI to choose (what it is and the style are always said).
        if (f.key != u"subject" && f.key != u"style") c->lineEdit()->setPlaceholderText(qtr("Up to the AI"));
        blanks[f.key] = c;
        addRow(f.label.in(zh), c);
    }
    // The picture.
    // Size: the picture's long side in pixels (修正 2026-11-19, user: more resolutions), and its shape.
    auto* width = new QComboBox(panel);
    width->setObjectName(QStringLiteral("aiRenderWidth"));
    for (int w : {768, 1024, 1280, 1536, 1920, 2048, 2560, 3072, 3840, 4096, 6000}) {
        const QString note = w == 1920 ? QStringLiteral(" (Full HD)") : w == 2048 ? QStringLiteral(" (2K)") : w == 3840 ? QStringLiteral(" (4K UHD)")
                           : w == 4096 ? QStringLiteral(" (4K)") : QString();  // i18n: as is
        width->addItem(QString::number(w) + note, w);
    }
    width->addItem(qtr("As the view"), 0);
    width->setCurrentIndex(width->findData(1536));
    addRow(qtr("Long side (px)"), width);
    auto* ratio = new QComboBox(panel);
    ratio->setObjectName(QStringLiteral("aiRenderRatio"));
    ratio->addItem(qtr("As the view"), QStringLiteral("view"));
    for (const char* r : {"1:1", "4:3", "3:2", "16:9", "21:9", "4:5", "3:4", "2:3", "9:16"})
        ratio->addItem(QString::fromLatin1(r) + (QByteArray(r) == "4:5" || QByteArray(r) == "3:4" || QByteArray(r) == "2:3" || QByteArray(r) == "9:16"
                                                      ? qtr(" (upright)")
                                                      : QString()),
                       QString::fromLatin1(r));
    addRow(qtr("Aspect ratio"), ratio);
    auto* back = new QComboBox(panel);
    back->setObjectName(QStringLiteral("aiRenderBackground"));
    back->addItem(qtr("White"), QStringLiteral("white"));
    back->addItem(qtr("Black"), QStringLiteral("black"));
    back->addItem(qtr("Transparent"), QStringLiteral("transparent"));
    back->addItem(qtr("As the view"), QStringLiteral("view"));
    addRow(qtr("Background"), back);
    auto* mode = new QComboBox(panel);
    mode->setObjectName(QStringLiteral("aiRenderMode"));
    // As the view first (the user, 2026-12-13: the picture did not look like the scene). Then a white (light grey) model lit from one side (Shaded: Arctic has no light from one side, so a white picture showed
    // little but outlines); the objects' own colours (Rendered).
    mode->addItem(qtr("As the view"), QStringLiteral("view"));
    mode->addItem(qtr("White model"), QStringLiteral("Shaded"));
    mode->addItem(qtr("Object colours"), QStringLiteral("Rendered"));
    mode->addItem(qtr("Wireframe"), QStringLiteral("Wireframe"));
    mode->addItem(qtr("Line drawing"), QStringLiteral("Technical"));
    addRow(qtr("Display"), mode);
    box->addLayout(form);
    // Every choice as wide as the panel lets it be (their long words do not widen the panel; 修正 2026-11-19).
    for (QComboBox* c : panel->findChildren<QComboBox*>()) {
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        c->setMinimumContentsLength(6);
        c->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }
    form->setColumnStretch(1, 1);
    auto* lineBox = new QCheckBox(qtr("Also a line drawing"), panel);
    lineBox->setObjectName(QStringLiteral("aiRenderLine"));
    lineBox->setToolTip(qtr("For AI tools that draw from the lines of the model"));
    auto* depthBox = new QCheckBox(qtr("Also a depth picture"), panel);
    depthBox->setObjectName(QStringLiteral("aiRenderDepth"));
    depthBox->setToolTip(qtr("Near white, far dark: for AI tools that keep the model's depth"));
    box->addWidget(lineBox);
    box->addWidget(depthBox);

    // The prompts, made from the template; they can be changed before they go.
    box->addWidget(new QLabel(qtr("Prompt (Chinese, for you)"), panel));
    auto* promptZh = new QPlainTextEdit(panel);
    promptZh->setObjectName(QStringLiteral("aiRenderPromptZh"));
    promptZh->setFixedHeight(130);
    box->addWidget(promptZh);
    box->addWidget(new QLabel(qtr("Prompt (English, for the picture model)"), panel));
    auto* promptEn = new QPlainTextEdit(panel);
    promptEn->setObjectName(QStringLiteral("aiRenderPromptEn"));
    promptEn->setFixedHeight(130);
    box->addWidget(promptEn);

    // Handing it over.
    auto* send = new QPushButton(qtr("Send to AI (MCP)"), panel);
    send->setObjectName(QStringLiteral("aiRenderSend"));
    send->setToolTip(qtr("Keeps the picture and the prompt for a connected AI client: then tell it \"render with Sophicfire's AI Render settings\""));
    auto* copyImage = new QPushButton(qtr("Copy Picture"), panel);
    copyImage->setObjectName(QStringLiteral("aiRenderCopyImage"));
    auto* copyPrompt = new QPushButton(qtr("Copy Prompt"), panel);
    copyPrompt->setObjectName(QStringLiteral("aiRenderCopyPrompt"));
    auto* saveFolder = new QPushButton(qtr("Save to Folder"), panel);
    saveFolder->setObjectName(QStringLiteral("aiRenderSave"));
    auto* saveMine = new QPushButton(qtr("Save as My Template..."), panel);
    saveMine->setObjectName(QStringLiteral("aiRenderSaveMine"));
    auto* close = new QPushButton(qtr("Close"), panel);
    close->setObjectName(QStringLiteral("aiRenderClose"));
    auto* buttons = new QGridLayout;
    buttons->setSpacing(4);
    // One a row where the words are long, so the panel never has to be wider than its column.
    buttons->addWidget(send, 0, 0, 1, 2);
    buttons->addWidget(copyImage, 1, 0);
    buttons->addWidget(copyPrompt, 1, 1);
    buttons->addWidget(saveFolder, 2, 0, 1, 2);
    buttons->addWidget(saveMine, 3, 0, 1, 2);
    buttons->addWidget(close, 4, 0, 1, 2);
    for (QPushButton* b : {send, copyImage, copyPrompt, saveFolder, saveMine, close}) b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    box->addLayout(buttons);
    box->addStretch(1);

    // ---- what the controls do
    auto current = [lib, tmpl]() -> const airender::Template* { return lib->find(tmpl->currentData().toString()); };
    auto valuesNow = [blanks, zh] {
        QMap<QString, airender::Words> v;
        for (auto it = blanks.cbegin(); it != blanks.cend(); ++it) {
            QComboBox* c = it.value();
            const QStringList both = c->currentData().toStringList();
            // A choice from the list keeps both languages; words written in (or changed) are used for both.
            if (both.size() == 2 && c->currentText() == (zh ? both[0] : both[1])) v[it.key()] = {both[0], both[1]};
            else v[it.key()] = {c->currentText(), c->currentText()};
        }
        return v;
    };
    auto remakePrompts = [lib, current, valuesNow, promptZh, promptEn] {
        const airender::Template* t = current();
        if (!t) return;
        const auto v = valuesNow();
        promptZh->setPlainText(airender::fill(*t, *lib, v, true));
        promptEn->setPlainText(airender::fill(*t, *lib, v, false));
    };
    // The capture: the active viewport drawn again as asked.
    auto picture = [this, width, ratio, back, mode](int forLongSide, const QString& asMode, bool depth, QString* why) -> QImage {
        ViewportWidget* vp = activeViewport();
        if (!vp) return {};
        const qreal dpr = vp->devicePixelRatioF();
        const int viewW = std::max(1, int(vp->width() * dpr)), viewH = std::max(1, int(vp->height() * dpr));
        // The shape: the view's, or w:h; the long side as chosen (the view's own long side for "As the view").
        double aspect = double(viewW) / viewH;
        if (const QStringList wh = ratio->currentData().toString().split(QLatin1Char(':')); wh.size() == 2 && wh[0].toDouble() > 0 && wh[1].toDouble() > 0)
            aspect = wh[0].toDouble() / wh[1].toDouble();
        int longSide = forLongSide > 0 ? forLongSide : width->currentData().toInt();
        if (longSide <= 0) longSide = std::max(viewW, viewH);
        ViewportWidget::CaptureOptions o;
        o.width = aspect >= 1 ? longSide : std::max(1, int(std::lround(longSide * aspect)));
        o.height = aspect >= 1 ? std::max(1, int(std::lround(longSide / aspect))) : longSide;
        o.hideSelection = true;
        o.depth = depth;
        o.mode = ViewportWidget::displayModeNamed(asMode.isEmpty() ? mode->currentData().toString() : asMode);  // "view": none, the view's own
        o.whiteModel = asMode.isEmpty() && mode->currentData().toString() == u"Shaded";
        const QString b = back->currentData().toString();
        if (b == u"white") o.background = QColor(Qt::white);
        else if (b == u"black") o.background = QColor(Qt::black);
        else if (b == u"transparent") o.transparent = true;
        if (!asMode.isEmpty() && b != u"black") o.background = QColor(Qt::white), o.transparent = false;  // a line drawing: black on white
        return vp->capture(o, why);
    };
    // What the preview was last drawn from (the view, the model), and how long it took.
    struct Drawn {
        std::vector<double> view, seen;
        std::uint64_t model = 0;
        qint64 ms = 0;
        QElapsedTimer still;
    };
    auto drawn = std::make_shared<Drawn>();
    auto viewNow = [this] {
        ViewportWidget* vp = activeViewport();
        std::vector<double> k = vp ? vp->pictureKey() : std::vector<double>{};
        k.push_back(vp ? double(m_viewports.indexOf(vp)) : -2);
        return k;
    };
    auto showPreview = [this, preview, picture, scroll, drawn, viewNow] {
        QWidget* panel = scroll->viewport();
        QString why;
        drawn->view = viewNow();
        drawn->model = m_doc.changeCount();
        QElapsedTimer took;
        took.start();
        const struct Done {
            Drawn& d;
            QElapsedTimer& t;
            ~Done() { d.ms = t.elapsed(); }
        } done{*drawn, took};
        const QImage img = picture(std::max(240, panel->width() * 2 - 40), QString(), false, &why);
        if (img.isNull()) {
            preview->setText(why.isEmpty() ? qtr("No viewport to draw.") : why);
            return;
        }
        // As wide as the panel, at most 320 high (an upright shape would make it very tall).
        const QPixmap shown = QPixmap::fromImage(img).scaled(QSize(std::max(160, panel->width() - 20), 320), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        preview->setFixedHeight(shown.height() + 2);  // as tall as the view's shape needs
        preview->setPixmap(shown);
    };
    auto applyTemplate = [this, lib, current, blanks, back, mode, ratio, viewHint, zh, remakePrompts, showPreview] {
        const airender::Template* t = current();
        if (!t) return;
        for (auto it = blanks.cbegin(); it != blanks.cend(); ++it) {
            const QSignalBlocker b(it.value());
            const airender::Words w = t->values.value(it.key());
            const int i = it.value()->findText(w.in(zh));
            if (i >= 0) it.value()->setCurrentIndex(i);
            else it.value()->setEditText(w.in(zh).isEmpty() ? w.in(!zh) : w.in(zh));
            if (QLineEdit* e = it.value()->lineEdit()) e->setCursorPosition(0);  // the words' start shown, not their end
        }
        // Card 65D: a building made in an architectural style brings that style's own words for the picture
        // (materials.prompt: its materials, light and mood) into the Materials blank of the architecture templates.
        if (QComboBox* m = blanks.value(QStringLiteral("material")); m && t->id.startsWith(QStringLiteral("arch."))) {
            const QString words = aiRenderStyleMaterials();
            if (!words.isEmpty()) {
                const QSignalBlocker b(m);
                m->setEditText(words);
                if (QLineEdit* e = m->lineEdit()) e->setCursorPosition(0);
            }
        }
        {
            const QSignalBlocker b1(back), b2(mode), b3(ratio);
            back->setCurrentIndex(std::max(0, back->findData(t->background)));
            mode->setCurrentIndex(std::max(0, mode->findData(t->mode)));
            ratio->setCurrentIndex(std::max(0, ratio->findData(t->ratio)));
        }
        viewHint->setText(t->view.in(zh).isEmpty() ? QString() : qtr("Suits: %1").arg(t->view.in(zh)));
        viewHint->setVisible(!t->view.in(zh).isEmpty());
        remakePrompts();
        showPreview();
    };
    connect(tmpl, qOverload<int>(&QComboBox::activated), this, [applyTemplate](int) { applyTemplate(); });
    for (QComboBox* c : blanks) {
        connect(c, qOverload<int>(&QComboBox::activated), this, [remakePrompts](int) { remakePrompts(); });
        connect(c, &QComboBox::editTextChanged, this, [remakePrompts](const QString&) { remakePrompts(); });
    }
    for (QComboBox* c : {back, mode, ratio}) connect(c, qOverload<int>(&QComboBox::activated), this, [showPreview](int) { showPreview(); });
    connect(refreshButton, &QPushButton::clicked, this, [showPreview] { showPreview(); });
    // The picture follows the view and the model: drawn again once both have been still for a moment (longer for a model
    // that takes long to draw), no command or drag running.
    auto* follow = new QTimer(panel);
    follow->setInterval(200);
    connect(follow, &QTimer::timeout, this, [this, scroll, drawn, viewNow, showPreview] {
        if (!scroll->isVisible() || drawn->view.empty()) return;
        std::vector<double> now = viewNow();
        if (now == drawn->view && m_doc.changeCount() == drawn->model) return;
        now.push_back(double(m_doc.changeCount()));
        if (now != drawn->seen || QApplication::mouseButtons() != Qt::NoButton || m_runner.active()) {
            drawn->seen = std::move(now);
            drawn->still.start();
            return;
        }
        if (drawn->still.elapsed() < std::clamp<qint64>(2 * drawn->ms, 300, 3000)) return;
        showPreview();
    });
    follow->start();

    // The pictures and prompts as they are now; empty when the main picture could not be drawn (said).
    auto job = [this, picture, lineBox, depthBox, promptZh, promptEn, current, zh]() -> std::shared_ptr<AiRenderJobData> {
        QString why;
        const QImage main = picture(0, QString(), false, &why);
        if (main.isNull()) {
            say(qtr("AI Render: the picture could not be drawn: %1").arg(why));
            return nullptr;
        }
        auto j = std::make_shared<AiRenderJobData>();
        j->png = pngOf(main);
        if (lineBox->isChecked()) j->line = pngOf(picture(0, QStringLiteral("Technical"), false, &why));
        if (depthBox->isChecked()) j->depth = pngOf(picture(0, QString(), true, &why));
        j->zh = promptZh->toPlainText().trimmed();
        j->en = promptEn->toPlainText().trimmed();
        if (const airender::Template* t = current()) j->name = t->name.in(zh);
        j->when = QDateTime::currentDateTime();
        return j;
    };
    connect(send, &QPushButton::clicked, this, [this, job] {
        if (!aiControl()) {
            const auto a = QMessageBox::question(this, qtr("AI Render"), qtr("AI control is off, so no AI client can take the picture. Turn it on?"),
                                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
            if (a != QMessageBox::Yes) return;
            setAiControl(true);
        }
        auto j = job();
        if (!j) return;
        m_aiRenderJob = j;
        say(qtr("AI Render: the picture and the prompt are ready. In your AI client, say: render with Sophicfire's AI Render settings "
                "(it takes them with get_render_request). Not connected yet: the button next to AI control connects a client."));
    });
    connect(copyImage, &QPushButton::clicked, this, [this, job] {
        auto j = job();
        if (!j) return;
        QImage img;
        img.loadFromData(j->png, "PNG");
        QApplication::clipboard()->setMimeData(ViewportWidget::clipboardData(img));
        say(qtr("AI Render: the picture is on the clipboard; paste it into the AI, then copy the prompt."));
    });
    connect(copyPrompt, &QPushButton::clicked, this, [this, promptZh, promptEn] {
        QApplication::clipboard()->setText(promptEn->toPlainText().trimmed() + QStringLiteral("\n\n") + promptZh->toPlainText().trimmed());
        say(qtr("AI Render: the prompt (English, then Chinese) is on the clipboard."));
    });
    connect(saveFolder, &QPushButton::clicked, this, [this, job] {
        auto j = job();
        if (!j) return;
        const QDir dir(QDir(aiRenderOutputRoot()).filePath(j->when.toString(QStringLiteral("yyyyMMdd-HHmmss"))));
        QDir().mkpath(dir.path());
        auto write = [&](const QString& name, const QByteArray& bytes) {
            if (bytes.isEmpty()) return;
            QFile f(dir.filePath(name));
            if (f.open(QIODevice::WriteOnly)) f.write(bytes);
        };
        write(QStringLiteral("picture.png"), j->png);
        write(QStringLiteral("lines.png"), j->line);
        write(QStringLiteral("depth.png"), j->depth);
        write(QStringLiteral("prompt.txt"),
              (QStringLiteral("English:\n") + j->en + QStringLiteral("\n\n中文：\n") + j->zh + QStringLiteral("\n")).toUtf8());  // i18n: as is (both languages given)
        say(qtr("AI Render: saved to %1").arg(dir.path()));
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir.path()));
    });
    connect(saveMine, &QPushButton::clicked, this, [this, lib, current, valuesNow, promptZh, promptEn, back, mode, ratio, fillTemplates, tmpl, zh] {
        const airender::Template* t = current();
        if (!t) return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, qtr("Save as My Template"), qtr("Name:"), QLineEdit::Normal,
                                                   t->mine ? t->name.in(zh) : t->name.in(zh) + qtr(" (mine)"), &ok)
                                 .trimmed();
        if (!ok || name.isEmpty()) return;
        airender::Template mine = *t;
        mine.name = {name, name};
        mine.category = {QStringLiteral("我的"), QStringLiteral("Mine")};  // i18n: as is (both languages given)
        mine.prompt = {promptZh->toPlainText().trimmed(), promptEn->toPlainText().trimmed()};
        mine.values = valuesNow();
        mine.background = back->currentData().toString();
        mine.mode = mode->currentData().toString();
        mine.ratio = ratio->currentData().toString();
        mine.avoid = {};  // already at the end of the prompts as they are now
        QString why;
        const QString file = airender::saveMine(aiRenderTemplatesFolder(), mine, &why);
        if (file.isEmpty()) {
            say(qtr("AI Render: the template could not be saved: %1").arg(why));
            return;
        }
        airender::loadMine(aiRenderTemplatesFolder(), *lib);
        fillTemplates();
        tmpl->setCurrentIndex(std::max(0, tmpl->findData(QStringLiteral("mine.") + QFileInfo(file).completeBaseName())));
        say(qtr("AI Render: saved as your template \"%1\" (%2).").arg(name, file));
    });
    connect(close, &QPushButton::clicked, this, [this] { m_panels->setCurrentIndex(m_aiRenderBefore); });

    m_aiRenderRefresh = [this, tmpl, applyTemplate, current, remakePrompts, showPreview, promptEn] {
        // First opened: a General template (the first), or the daylight one for a building made in an architectural style.
        if (promptEn->toPlainText().isEmpty() && !aiRenderStyleMaterials().isEmpty())
            tmpl->setCurrentIndex(std::max(0, tmpl->findData(QStringLiteral("arch.day"))));
        if (promptEn->toPlainText().isEmpty() && current()) applyTemplate();
        else showPreview();
        (void)remakePrompts;
    };
    m_aiRenderPanel = scroll;
    m_panels->addWidget(scroll);
}

QString MainWindow::aiRenderStyleMaterials() const
{
    // Card 65D: the document's buildings' styles (most pieces first), each its materials.prompt; two or three styles
    // each named before their words.
    const auto prompts = dn::arch::style::materialsPromptsIn(m_doc);
    QStringList parts;
    for (const auto& p : prompts)
        parts << (prompts.size() == 1 ? QString::fromStdString(p.prompt) : QString::fromStdString(p.name) + QStringLiteral(": ") + QString::fromStdString(p.prompt));
    return parts.join(QStringLiteral("; "));
}

QJsonObject MainWindow::renderRequest()
{
    // Through MCP (get_render_request): the picture and prompt the user sent; nothing yet: what to do.
    if (!m_aiRenderJob)
        return {{"ok", false},
                {"error", QStringLiteral("Nothing to render yet: ask the user to open AI Render in Sophicfire (the button next to the capture buttons under "
                                         "the viewports, or type AIRender), choose a template and press Send to AI.")}};
    const AiRenderJobData& j = *m_aiRenderJob;
    QJsonObject o{{"ok", true}, {"template", j.name}, {"prompt_en", j.en}, {"prompt_zh", j.zh}, {"when", j.when.toString(Qt::ISODate)},
                  {"png", QString::fromLatin1(j.png.toBase64())}};
    if (!j.line.isEmpty()) o["lines_png"] = QString::fromLatin1(j.line.toBase64());
    if (!j.depth.isEmpty()) o["depth_png"] = QString::fromLatin1(j.depth.toBase64());
    say(QStringLiteral("[AI] took the AI Render picture and prompt (%1)").arg(j.name));  // i18n: as is (the channel's own lines are English)
    return o;
}
