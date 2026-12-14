// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41B (docs/commands/diagram.md): see DiagramWindow.h.
#include "FloatAboveMain.h"
#include "DiagramWindow.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

#include "DiagramPaint.h"
#include "Language.h"

QString diagramUserStylesFolder()
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("diagram_styles"));
}

QString reloadDiagramUserStyles()
{
    const dn::DiagramUserStyles u = dn::loadUserDiagramStyles(diagramUserStylesFolder().toStdString());
    QStringList bad;
    for (const auto& [file, why] : u.problems) bad << QStringLiteral("%1: %2").arg(QString::fromStdString(file), QString::fromStdString(why));
    return bad.isEmpty() ? QString() : qtr("style file not used: %1", bad.join(QStringLiteral("; ")));
}

DiagramWindow::DiagramWindow(QWidget* parent, Provider provider)
    : QWidget(parent, kFloatAboveMain), m_provider(std::move(provider))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setObjectName(QStringLiteral("DiagramWindow"));
    setWindowTitle(qtr("Diagram"));
    resize(1000, 760);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(6);
    m_source = new QComboBox(this);
    m_source->setObjectName(QStringLiteral("diagramSource"));
    m_source->addItems({qtr("Selected objects"), qtr("Diagram layers (one tile each)"), qtr("Everything shown"),
                        qtr("Example: six steps"), qtr("Example: curved roof"), qtr("Storyboard frames (one tile each)"),
                        qtr("Music score: four steps (score, rhythm, grid, mass)")});  // card 77J (64D): source 6
    m_view = new QComboBox(this);
    m_view->setObjectName(QStringLiteral("diagramView"));
    m_view->addItems({qtr("Axonometric"), qtr("Plan"), qtr("Section"), qtr("Viewport direction")});
    m_style = new QComboBox(this);
    m_style->setObjectName(QStringLiteral("diagramStyle"));
    m_styleProblems = reloadDiagramUserStyles();
    fillStyles(QString());
    bar->addWidget(new QLabel(qtr("Draw"), this));
    bar->addWidget(m_source, 2);
    bar->addWidget(new QLabel(qtr("View"), this));
    bar->addWidget(m_view, 1);
    bar->addWidget(new QLabel(qtr("Style"), this));
    bar->addWidget(m_style, 1);
    root->addLayout(bar);

    // Card 42B: the kind of diagram, how an exploded axon splits and its gap; the user's styles.
    auto* kinds = new QHBoxLayout;
    kinds->setSpacing(6);
    m_kind = new QComboBox(this);
    m_kind->setObjectName(QStringLiteral("diagramKind"));
    m_kind->addItems({qtr("Steps (a tile each)"), qtr("Exploded axon"), qtr("Programme stack"), qtr("Section perspective")});
    m_explodeBy = new QComboBox(this);
    m_explodeBy->setObjectName(QStringLiteral("diagramExplodeBy"));
    m_explodeBy->addItems({qtr("By floor"), qtr("By layer"), qtr("By part")});
    m_gap = new QDoubleSpinBox(this);
    m_gap->setObjectName(QStringLiteral("diagramGap"));
    m_gap->setRange(0, 5);
    m_gap->setSingleStep(0.1);
    m_gap->setDecimals(2);
    m_gap->setSpecialValueText(qtr("Gap: style's"));
    m_gap->setMinimum(-0.01);
    m_gap->setValue(-0.01);
    m_gap->setMinimumWidth(130);
    m_gap->setToolTip(qtr("The gap between the parts, times a typical part's height (the lowest value: the style's)"));
    auto* dup = new QPushButton(qtr("Duplicate style..."), this);
    dup->setObjectName(QStringLiteral("diagramDuplicateStyle"));
    dup->setToolTip(qtr("Copy the chosen style into your styles folder as a new file; change its colours, lines and fonts there"));
    auto* folder = new QPushButton(qtr("Open styles folder"), this);
    folder->setObjectName(QStringLiteral("diagramStylesFolder"));
    kinds->addWidget(new QLabel(qtr("Kind"), this));
    kinds->addWidget(m_kind, 1);
    kinds->addWidget(m_explodeBy);
    kinds->addWidget(m_gap);
    kinds->addStretch(1);
    kinds->addWidget(dup);
    kinds->addWidget(folder);
    root->addLayout(kinds);
    connect(dup, &QPushButton::clicked, this, [this] { duplicateStyle(); });
    connect(folder, &QPushButton::clicked, this, [this] { openStylesFolder(); });

    auto* text = new QHBoxLayout;
    m_title = new QLineEdit(this);
    m_title->setObjectName(QStringLiteral("diagramTitle"));
    m_title->setPlaceholderText(qtr("Title, e.g. EXTRUDE  挤出"));
    m_caption = new QLineEdit(this);
    m_caption->setObjectName(QStringLiteral("diagramCaption"));
    m_caption->setPlaceholderText(qtr("One sentence under the title"));
    text->addWidget(m_title, 1);
    text->addWidget(m_caption, 2);
    root->addLayout(text);

    m_scroll = new QScrollArea(this);
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea { background: #f4f4f2; border: none; }"));
    m_picture = new QLabel(m_scroll);
    m_picture->setAlignment(Qt::AlignCenter);
    m_scroll->setWidget(m_picture);
    m_scroll->setWidgetResizable(true);
    root->addWidget(m_scroll, 1);

    auto* foot = new QHBoxLayout;
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("diagramStatus"));
    m_status->setWordWrap(true);
    foot->addWidget(m_status, 1);
    for (const auto& [ext, label] : {std::pair<QString, QString>{QStringLiteral("svg"), qtr("Export SVG...")},
                                     {QStringLiteral("pdf"), qtr("Export PDF...")},
                                     {QStringLiteral("png"), qtr("Export PNG (2x)...")}}) {
        auto* b = new QPushButton(label, this);
        b->setObjectName(QStringLiteral("diagramExport_") + ext);
        connect(b, &QPushButton::clicked, this, [this, ext = ext] { exportAs(ext); });
        foot->addWidget(b);
    }
    root->addLayout(foot);

    auto again = [this] { refresh(); };
    connect(m_source, &QComboBox::currentIndexChanged, this, again);
    connect(m_view, &QComboBox::currentIndexChanged, this, again);
    connect(m_style, &QComboBox::currentIndexChanged, this, again);
    connect(m_kind, &QComboBox::currentIndexChanged, this, again);
    connect(m_explodeBy, &QComboBox::currentIndexChanged, this, again);
    connect(m_gap, &QDoubleSpinBox::valueChanged, this, again);
    connect(m_title, &QLineEdit::editingFinished, this, again);
    connect(m_caption, &QLineEdit::editingFinished, this, again);
}

void DiagramWindow::setChoice(int source, int view)
{
    const QSignalBlocker a(m_source), b(m_view);
    m_source->setCurrentIndex(std::clamp(source, 0, m_source->count() - 1));
    m_view->setCurrentIndex(std::clamp(view, 0, m_view->count() - 1));
}

void DiagramWindow::setFixedSource(const QString& label)
{
    const QSignalBlocker a(m_source);
    m_source->clear();
    m_source->addItem(label);
    m_source->setEnabled(false);
}

void DiagramWindow::setKind(int kind, int explodeBy, const QString& style)
{
    const QSignalBlocker a(m_kind), b(m_explodeBy), c(m_style);
    m_kind->setCurrentIndex(std::clamp(kind, 0, m_kind->count() - 1));
    m_explodeBy->setCurrentIndex(std::clamp(explodeBy, 0, m_explodeBy->count() - 1));
    if (!style.isEmpty()) fillStyles(style);
}

void DiagramWindow::fillStyles(const QString& select)
{
    const QSignalBlocker block(m_style);
    const QString keep = select.isEmpty() ? m_style->currentData().toString() : select;
    m_style->clear();
    for (const dn::DiagramStyle* s : dn::allDiagramStyles()) {
        QString label = QStringLiteral("%1 %2").arg(QString::fromStdString(s->name), QString::fromStdString(s->nameZh));
        if (s->name == s->nameZh) label = QString::fromStdString(s->name);
        if (!s->file.empty()) label += QStringLiteral(" (") + qtr("mine") + u')';
        m_style->addItem(label, QString::fromStdString(s->id));
    }
    const int at = m_style->findData(keep);
    m_style->setCurrentIndex(at >= 0 ? at : 0);
}

void DiagramWindow::duplicateStyle()
{
    const dn::DiagramStyle& from = dn::diagramStyle(m_style->currentData().toString().toStdString());
    bool ok = false;
    const QString name = QInputDialog::getText(this, qtr("Duplicate style"), qtr("A name for the new style (its file goes in your styles folder):"),
                                               QLineEdit::Normal, QString::fromStdString(from.name) + QStringLiteral(" copy"), &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    std::string why;
    const std::string path = dn::duplicateDiagramStyle(from, diagramUserStylesFolder().toStdString(), name.trimmed().toStdString(), &why);
    if (path.empty()) {
        m_status->setText(qtr("Diagram: the style was not copied: %1", QString::fromStdString(why)));
        return;
    }
    m_styleProblems = reloadDiagramUserStyles();
    QString id;
    for (const dn::DiagramStyle* s : dn::allDiagramStyles())
        if (s->file == path) id = QString::fromStdString(s->id);
    fillStyles(id);
    refresh();
    m_status->setText(qtr("Diagram: style copied to %1; change it in a text editor, then choose it again to see it.", QString::fromStdString(path)) +
                      (m_styleProblems.isEmpty() ? QString() : QStringLiteral(" · ") + m_styleProblems));
}

void DiagramWindow::openStylesFolder()
{
    const QString folder = diagramUserStylesFolder();
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

void DiagramWindow::refresh()
{
    m_request = m_provider(m_source->currentIndex(), m_view->currentIndex(), m_title->text(), m_caption->text());
    // Card 42B: the user's styles read again (an edit shows at once), the kind and its options.
    m_styleProblems = reloadDiagramUserStyles();
    fillStyles(QString());
    const std::string styleId = m_style->currentData().toString().toStdString();
    m_request.style = &dn::diagramStyle(styleId);
    m_request.kind = dn::DiagramKind(std::clamp(m_kind->currentIndex(), 0, 3));
    m_request.explodeBy = m_explodeBy->currentIndex() == 1 ? "layer" : m_explodeBy->currentIndex() == 2 ? "part" : "floor";
    m_request.explodeGap = m_gap->value() < 0 ? -1 : m_gap->value();
    m_explodeBy->setEnabled(m_request.kind == dn::DiagramKind::Exploded);
    m_gap->setEnabled(m_request.kind == dn::DiagramKind::Exploded || m_request.kind == dn::DiagramKind::ProgramStack);
    m_sheet = dn::buildDiagram(m_request);
    const dn::DiagramCheck c = dn::checkDiagram(m_sheet, &m_request);
    QStringList msg;
    msg << qtr("%1 tiles", int(m_sheet.tiles.size()));
    if (!m_styleProblems.isEmpty()) msg << m_styleProblems;
    if (m_sheet.tiles.empty()) msg << qtr("nothing to draw: select objects, or make a layer named Diagram with a sublayer per step");
    msg << (c.ok() ? qtr("checks: all good") : qtr("checks: %1", QString::fromStdString(c.problems.front())));
    for (const auto& n : m_sheet.notes) msg << QString::fromStdString(n);
    m_status->setText(msg.join(QStringLiteral(" · ")));
    showPicture();
}

void DiagramWindow::showPicture()
{
    if (m_sheet.tiles.empty()) {
        m_picture->setPixmap(QPixmap());
        return;
    }
    const double avail = std::max(200, m_scroll->viewport()->width() - 24);
    const double dpr = devicePixelRatioF();
    const double scale = std::min(2.0, avail / m_sheet.width) * dpr;
    QImage img = diagramImage(m_sheet, scale);
    img.setDevicePixelRatio(dpr);
    m_picture->setPixmap(QPixmap::fromImage(img));
}

void DiagramWindow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    showPicture();
}

QString DiagramWindow::exportTo(const QString& path)
{
    QString why;
    if (!writeDiagramFile(m_sheet, path, &why)) return qtr("Diagram: %1 was not written: %2", QFileInfo(path).fileName(), why);
    return qtr("Diagram: written to %1", path);
}

void DiagramWindow::exportAs(const QString& ext)
{
    if (m_sheet.tiles.empty()) return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString filter = ext == u"svg" ? qtr("SVG drawing (*.svg)") : ext == u"pdf" ? qtr("PDF (*.pdf)") : qtr("PNG picture (*.png)");
    QString path = QFileDialog::getSaveFileName(this, qtr("Export diagram"), dir + QStringLiteral("/diagram.") + ext, filter);
    if (path.isEmpty()) return;
    if (QFileInfo(path).suffix().compare(ext, Qt::CaseInsensitive) != 0) path += u'.' + ext;
    m_status->setText(exportTo(path));
}
