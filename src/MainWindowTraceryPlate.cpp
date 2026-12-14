// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47F (docs/commands/tracery.md section 17): the window's side of TraceryDrawing: the plate (core/TraceryPlate.h)
// shown with a step slider that replays the construction (Play steps through it), Export SVG / PNG; or one frame written
// to the file File= names (.svg as it is, .png drawn at twice its size).
#include <algorithm>
#include <memory>

#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QImage>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QSvgRenderer>
#include <QTimer>
#include <QVBoxLayout>

#include "Language.h"
#include "MainWindow.h"
#include "core/TraceryPlate.h"

namespace {

QImage plateImage(const std::string& svg, double scale)
{
    QSvgRenderer r(QByteArray::fromStdString(svg));
    if (!r.isValid()) return {};
    const QSize s = (QSizeF(r.defaultSize()) * scale).toSize();
    QImage img(s, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    r.render(&p);
    return img;
}

bool writePlate(const std::string& svg, const QString& path, QString* why)
{
    if (path.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly)) return *why = f.errorString(), false;
        f.write(QByteArray::fromStdString(svg));
        return true;
    }
    const QImage img = plateImage(svg, 2.0);
    if (img.isNull()) return *why = QStringLiteral("the drawing did not render"), false;
    if (!img.save(path)) return *why = QStringLiteral("could not save %1").arg(path), false;
    return true;
}

// A label that shows one SVG frame scaled to fit, sharp at any size.
class PlateView : public QLabel {
public:
    explicit PlateView(QWidget* parent) : QLabel(parent)
    {
        setAlignment(Qt::AlignCenter);
        setMinimumSize(480, 320);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void show(const std::string& svg)
    {
        m_svg = svg;
        redraw();
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QLabel::resizeEvent(e);
        redraw();
    }

private:
    std::string m_svg;
    void redraw()
    {
        QSvgRenderer r(QByteArray::fromStdString(m_svg));
        if (!r.isValid()) return;
        const qreal dpr = devicePixelRatioF();
        QSizeF s = r.defaultSize();
        s.scale(QSizeF(width(), height()), Qt::KeepAspectRatio);
        QImage img((s * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
        if (img.isNull()) return;
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        r.render(&p);
        p.end();
        img.setDevicePixelRatio(dpr);
        setPixmap(QPixmap::fromImage(img));
    }
};

}  // namespace

void MainWindow::setUpTraceryPlate()
{
    m_runner.setPlateOut([this](const std::vector<std::string>& frames, const std::vector<std::string>& captions, int at, const std::string& title,
                                const std::string& path) { return showTraceryPlate(frames, captions, at, title, path); });
}

// Test only (control "tracery_plate_ui" {name, stage}): the plate window opened as TraceryDrawing opens it for a person
// (a control request counts as an AI client, for whom the command opens no window).
QJsonObject MainWindow::traceryPlateUi(const QJsonObject& req)
{
    std::string why;
    auto src = dn::tracery::plateSource(m_doc, req.value(QStringLiteral("name")).toString().toStdString(), why);
    if (!src) return {{"ok", false}, {"error", QString::fromStdString(why)}};
    const auto stages = dn::tracery::plateStages(*src);
    std::vector<std::string> frames, captions;
    for (size_t i = 0; i < stages.size(); ++i) {
        dn::tracery::PlateOptions o;
        o.stage = int(i);
        frames.push_back(dn::tracery::plateSvg(*src, o));
        captions.push_back(stages[i].kind + ": " + stages[i].line);
    }
    frames.push_back(dn::tracery::plateSvg(*src, {}));
    captions.push_back("the whole plate");
    const int at = req.value(QStringLiteral("stage")).toInt(int(frames.size()) - 1);
    const std::string err = showTraceryPlate(frames, captions, at, src->name, "");
    if (!err.empty()) return {{"ok", false}, {"error", QString::fromStdString(err)}};
    return {{"ok", true}, {"stages", int(stages.size())}};
}

std::string MainWindow::showTraceryPlate(const std::vector<std::string>& frames, const std::vector<std::string>& captions, int at, const std::string& title,
                                         const std::string& path)
{
    {
        if (frames.empty()) return "nothing to draw";
        at = std::clamp(at, 0, int(frames.size()) - 1);
        if (!path.empty()) {
            QString why;
            if (!writePlate(frames[size_t(at)], QString::fromStdString(path), &why)) return why.toStdString();
            return {};
        }
        auto* w = new QWidget(this, Qt::Window);
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->setObjectName(QStringLiteral("traceryPlate"));
        w->setWindowTitle(qtr("Tracery plate: %1", QString::fromStdString(title)));
        auto* lay = new QVBoxLayout(w);
        auto* view = new PlateView(w);
        lay->addWidget(view, 1);
        auto* caption = new QLabel(w);
        caption->setObjectName(QStringLiteral("traceryPlateCaption"));
        caption->setWordWrap(true);
        lay->addWidget(caption);
        auto* row = new QHBoxLayout;
        auto* play = new QPushButton(qtr("Play"), w);
        play->setObjectName(QStringLiteral("traceryPlatePlay"));
        auto* slider = new QSlider(Qt::Horizontal, w);
        slider->setObjectName(QStringLiteral("traceryPlateSlider"));
        slider->setRange(0, int(frames.size()) - 1);
        slider->setPageStep(1);
        slider->setTickPosition(QSlider::TicksBelow);
        auto* count = new QLabel(w);
        row->addWidget(play);
        row->addWidget(slider, 1);
        row->addWidget(count);
        auto kept = std::make_shared<std::vector<std::string>>(frames);
        auto caps = std::make_shared<std::vector<std::string>>(captions);
        auto show = [view, caption, count, kept, caps](int i) {
            view->show((*kept)[size_t(i)]);
            caption->setText(QString::fromStdString(i < int(caps->size()) ? (*caps)[size_t(i)] : std::string()));
            count->setText(QStringLiteral("%1 / %2").arg(i + 1).arg(kept->size()));
        };
        QObject::connect(slider, &QSlider::valueChanged, w, show);
        auto* timer = new QTimer(w);
        timer->setInterval(700);
        QObject::connect(timer, &QTimer::timeout, w, [slider, timer, play] {
            if (slider->value() >= slider->maximum()) {
                timer->stop();
                play->setText(qtr("Play"));
                return;
            }
            slider->setValue(slider->value() + 1);
        });
        QObject::connect(play, &QPushButton::clicked, w, [slider, timer, play] {
            if (timer->isActive()) {
                timer->stop();
                play->setText(qtr("Play"));
                return;
            }
            if (slider->value() >= slider->maximum()) slider->setValue(0);
            timer->start();
            play->setText(qtr("Pause"));
        });
        auto* status = new QLabel(w);
        for (const char* ext : {"SVG", "PNG"}) {
            auto* b = new QPushButton(qtr("Export %1", QString::fromLatin1(ext)), w);
            const QString e = QString::fromLatin1(ext).toLower();
            QObject::connect(b, &QPushButton::clicked, w, [w, kept, slider, e, status, title] {
                const QString file = QFileDialog::getSaveFileName(w, qtr("Export"), QString::fromStdString(title) + QStringLiteral(".") + e, QStringLiteral("*.") + e);
                if (file.isEmpty()) return;
                QString why;
                status->setText(writePlate((*kept)[size_t(slider->value())], file, &why) ? qtr("Written to %1", file) : why);
            });
            row->addWidget(b);
        }
        lay->addLayout(row);
        lay->addWidget(status);
        slider->setValue(at);
        show(at);
        w->resize(1200, 860);
        w->show();
        return {};
    }
}
