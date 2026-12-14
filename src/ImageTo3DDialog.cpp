// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card I3D (docs/commands/image_to_3d_launcher.md): the Image to 3D window (ImageTo3DDialog.h).
#include "ImageTo3DDialog.h"

#include <QDesktopServices>
#include <QDoubleValidator>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

#include "FloatAboveMain.h"
#include "Language.h"

namespace {

QStringList platformFiles()
{
    QStringList out;
    const QString own = qEnvironmentVariable("DNURBS_IMAGE_TO_3D_PLATFORMS");
    if (!own.isEmpty()) out << own;
#ifdef DNURBS_SOURCE_DIR
    out << QStringLiteral(DNURBS_SOURCE_DIR "/data/image_to_3d/platforms.json");
#endif
    out << QStringLiteral(":/image_to_3d/platforms.json");  // built in, for a program run without its sources
    return out;
}

QLabel* small(const QString& text, QWidget* parent)
{
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    QPalette p = l->palette();
    QColor c = p.color(QPalette::WindowText);
    c.setAlphaF(0.7);
    p.setColor(QPalette::WindowText, c);
    l->setPalette(p);
    return l;
}

}  // namespace

std::vector<ImageTo3DPlatform> imageTo3DPlatforms(QString* source, QString* error)
{
    std::vector<ImageTo3DPlatform> out;
    for (const QString& path : platformFiles()) {
        QFile f(path);
        if (!f.exists() || !f.open(QIODevice::ReadOnly)) continue;
        if (source) *source = path;
        QJsonParseError pe;
        const QJsonDocument d = QJsonDocument::fromJson(f.readAll(), &pe);
        if (!d.isObject()) {
            if (error) *error = qtr("%1 is not valid JSON: %2", path, pe.errorString());
            return out;
        }
        for (const QJsonValue& v : d.object().value(QStringLiteral("platforms")).toArray()) {
            const QJsonObject o = v.toObject();
            ImageTo3DPlatform p;
            p.id = o.value(QStringLiteral("id")).toString();
            p.name = o.value(QStringLiteral("name")).toString();
            p.nameZh = o.value(QStringLiteral("name_zh")).toString();
            p.url = o.value(QStringLiteral("url")).toString();
            p.line = o.value(QStringLiteral("line")).toString();
            p.lineZh = o.value(QStringLiteral("line_zh")).toString();
            p.order = o.value(QStringLiteral("order")).toInt(int(out.size()) * 10);
            const QUrl u(p.url, QUrl::StrictMode);
            if (p.name.isEmpty() || !u.isValid() || (u.scheme() != u"https" && u.scheme() != u"http")) continue;  // only web pages
            if (p.id.isEmpty()) p.id = p.name.toLower();
            out.push_back(p);
        }
        std::stable_sort(out.begin(), out.end(), [](const ImageTo3DPlatform& a, const ImageTo3DPlatform& b) { return a.order < b.order; });
        return out;
    }
    if (error) *error = qtr("No platform list found (data/image_to_3d/platforms.json).");
    return out;
}

bool imageTo3DOpenUrl(const QUrl& url)
{
    const QString log = qEnvironmentVariable("DNURBS_OPEN_URL_LOG");
    if (!log.isEmpty()) {
        QFile f(log);
        if (!f.open(QIODevice::Append | QIODevice::Text)) return false;
        QTextStream(&f) << url.toString() << '\n';
        return true;
    }
    return QDesktopServices::openUrl(url);
}

ImageTo3DDialog::ImageTo3DDialog(QWidget* parent, Hooks hooks) : QDialog(parent, kFloatAboveMain), m_hooks(std::move(hooks))
{
    floatAboveMain(this);  // stays above the main window (FloatAboveMain.h)
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("ImageTo3DDialog"));
    setWindowTitle(qtr("Image to 3D"));
    if (!m_hooks.openUrl) m_hooks.openUrl = imageTo3DOpenUrl;
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(8);

    auto* title = new QLabel(qtr("Image-to-3D platforms"), this);
    QFont tf = title->font();
    tf.setWeight(QFont::Bold);
    tf.setPointSizeF(tf.pointSizeF() * 1.2);
    title->setFont(tf);
    v->addWidget(title);
    v->addWidget(small(qtr("Each opens in your browser. You make the model on the platform's page and download it; "
                           "your picture is uploaded to that platform, never through Sophicfire, which keeps no account or key."),
                       this));
    auto* rows = new QWidget(this);
    rows->setObjectName(QStringLiteral("imageTo3DPlatforms"));
    m_rows = new QVBoxLayout(rows);
    m_rows->setContentsMargins(0, 4, 0, 4);
    m_rows->setSpacing(6);
    v->addWidget(rows);
    m_source = small(QString(), this);
    m_source->setObjectName(QStringLiteral("imageTo3DSource"));
    v->addWidget(m_source);

    auto* line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    v->addWidget(line);

    auto* how = small(qtr("Download the result as GLB (or OBJ), then import it here: it is stood up with +Z up on the ground, "
                          "its mirror plane on x = 0, marked as a reference on the layer \"Image to 3D\"."),
                      this);
    how->setObjectName(QStringLiteral("imageTo3DHowTo"));
    v->addWidget(how);
    auto* hrow = new QHBoxLayout;
    hrow->addWidget(new QLabel(qtr("Known height (model units, empty: not scaled):"), this));
    m_height = new QLineEdit(this);
    m_height->setObjectName(QStringLiteral("imageTo3DHeight"));
    m_height->setPlaceholderText(qtr("e.g. 800"));
    auto* val = new QDoubleValidator(0, 1e9, 4, m_height);
    val->setNotation(QDoubleValidator::StandardNotation);
    val->setLocale(QLocale::c());
    m_height->setValidator(val);
    m_height->setMaximumWidth(110);
    hrow->addWidget(m_height);
    hrow->addStretch(1);
    v->addLayout(hrow);
    auto* import = new QPushButton(qtr("Import generated result..."), this);
    import->setObjectName(QStringLiteral("imageTo3DImport"));
    connect(import, &QPushButton::clicked, this, [this] {
        if (m_hooks.chooseFile) {
            if (const QString path = m_hooks.chooseFile(); !path.isEmpty()) importFile(path);
            return;
        }
        // The file window once the click is over (an AI client pressing the button gets its answer, then works the window).
        QTimer::singleShot(0, this, [this] {
            const QString path = QFileDialog::getOpenFileName(this, qtr("Import generated result"), QString(),
                                                              qtr("Generated meshes (*.glb *.gltf *.obj *.stl);;glTF (*.glb *.gltf);;OBJ (*.obj);;STL (*.stl)"));
            if (!path.isEmpty()) importFile(path);
        });
    });
    v->addWidget(import, 0, Qt::AlignLeft);
    m_result = new QLabel(this);
    m_result->setObjectName(QStringLiteral("imageTo3DResult"));
    m_result->setWordWrap(true);
    m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(m_result);
    auto* next = small(qtr("Next: an organic shape can go on with QuadRemesh, then SubD; for a hard-surface object, build it again "
                           "with it as the reference (mesh_skeleton, MeshFit)."),
                       this);
    next->setObjectName(QStringLiteral("imageTo3DNext"));
    v->addWidget(next);
    v->addStretch(1);
    v->setSizeConstraint(QLayout::SetMinimumSize);  // never squeezed below its rows (they overlapped at a fixed height)
    reload();
    resize(560, sizeHint().height());
}

void ImageTo3DDialog::reload()
{
    while (QLayoutItem* it = m_rows->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    QString source, error;
    const auto list = imageTo3DPlatforms(&source, &error);
    const bool zh = dn::currentLanguage() == u"zh_CN";
    for (const ImageTo3DPlatform& p : list) {
        auto* row = new QWidget(m_rows->parentWidget());
        row->setObjectName(QStringLiteral("imageTo3DRow_") + p.id);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* words = new QVBoxLayout;
        words->setSpacing(1);
        auto* nameLabel = new QLabel(zh && !p.nameZh.isEmpty() ? p.nameZh : p.name, row);
        QFont nf = nameLabel->font();
        nf.setWeight(QFont::Bold);
        nameLabel->setFont(nf);
        nameLabel->setToolTip(p.url);
        words->addWidget(nameLabel);
        QLabel* lineLabel = small(zh && !p.lineZh.isEmpty() ? p.lineZh : p.line, row);
        lineLabel->setToolTip(p.url);
        words->addWidget(lineLabel);
        h->addLayout(words, 1);
        auto* open = new QPushButton(qtr("Open in browser"), row);
        open->setObjectName(QStringLiteral("imageTo3DOpen_") + p.id);
        open->setToolTip(p.url);
        const QUrl url(p.url);
        connect(open, &QPushButton::clicked, this, [this, url] {
            if (!m_hooks.openUrl(url)) setResult(qtr("Could not open %1.", url.toString()));
        });
        h->addWidget(open);
        m_rows->addWidget(row);
    }
    m_count = int(list.size());
    m_source->setText(error.isEmpty() ? qtr("The list: %1 (add or remove a platform there; no rebuild needed).", source) : error);
}

void ImageTo3DDialog::showEvent(QShowEvent* e)
{
    reload();  // the list file may have changed since the window was made
    QDialog::showEvent(e);
}

void ImageTo3DDialog::setResult(const QString& line) { m_result->setText(line); }

QString ImageTo3DDialog::result() const { return m_result->text(); }

double ImageTo3DDialog::knownHeight() const
{
    bool ok = false;
    const double h = QLocale::c().toDouble(m_height->text().trimmed(), &ok);
    return ok && h > 0 ? h : 0;
}

void ImageTo3DDialog::importFile(const QString& path)
{
    if (m_hooks.import) setResult(m_hooks.import(path, knownHeight()));
}
