// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PlaceholderIcon.h"

#include <QApplication>
#include <QFile>
#include <QHash>
#include <QIconEngine>
#include <QSvgRenderer>
#include <QPainter>
#include <QPixmap>
#include <QStyle>
#include <QStyleOption>
#include <functional>
#include <memory>

namespace PlaceholderIcon {

namespace {
// Card 56D (docs/commands/batch56_plan.md): an icon drawn only when it is first shown, at the size it is shown at.
// Drawing every button's icon at three sizes while the window was built took about 170 of the 215 ms the toolbars took,
// mostly for tabs not shown. The pixmaps made are kept (per size, mode and scale), shared by the icon's copies.
class DrawnLater : public QIconEngine {
public:
    using Draw = std::function<void(QPainter&, int)>;  // paint the icon in a square this many pixels wide
    explicit DrawnLater(Draw draw) : m_draw(std::make_shared<Draw>(std::move(draw))), m_made(std::make_shared<QHash<QString, QPixmap>>()) {}
    QIconEngine* clone() const override { return new DrawnLater(*this); }
    QString key() const override { return QStringLiteral("dn-drawn-later"); }
    bool isNull() override { return false; }
    QSize actualSize(const QSize& size, QIcon::Mode, QIcon::State) override { return size; }
    QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override { return {QSize(24, 24), QSize(48, 48), QSize(64, 64)}; }
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override
    {
        const qreal scale = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        painter->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, scale));
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override { return scaledPixmap(size, mode, state, 1.0); }
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State, qreal scale) override
    {
        const int side = std::max(1, int(std::lround(std::min(size.width(), size.height()) * scale)));
        const QString k = QStringLiteral("%1/%2").arg(side).arg(int(mode));
        if (auto it = m_made->constFind(k); it != m_made->cend()) {
            QPixmap pm = *it;
            pm.setDevicePixelRatio(scale);
            return pm;
        }
        QPixmap pm(side, side);
        pm.fill(Qt::transparent);
        {
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            (*m_draw)(p, side);
        }
        if (mode != QIcon::Normal && mode != QIcon::Active)
            if (auto* app = qobject_cast<QApplication*>(QCoreApplication::instance())) {
                QStyleOption opt(0);
                opt.palette = QGuiApplication::palette();
                pm = app->style()->generatedIconPixmap(mode, pm, &opt);
            }
        m_made->insert(k, pm);
        pm.setDevicePixelRatio(scale);
        return pm;
    }

private:
    std::shared_ptr<Draw> m_draw;
    std::shared_ptr<QHash<QString, QPixmap>> m_made;
};
}  // namespace

QString initials(const QString& commandName)
{
    QString out;
    for (int i = 0; i < commandName.size() && out.size() < 3; ++i) {
        const QChar c = commandName[i];
        const bool startsWord = i == 0 || c.isUpper() || (c.isDigit() && !commandName[i - 1].isDigit());
        if (startsWord && c.isLetterOrNumber()) out += c.toUpper();
    }
    if (out.size() == 1 && commandName.size() > 1) out += commandName[1].toLower();
    return out.isEmpty() ? QStringLiteral("?") : out;
}

QIcon make(const QString& commandName, bool muted)
{
    static QHash<QString, QIcon> cache;
    const QString key = commandName + (muted ? QStringLiteral("|m") : QStringLiteral("|n"));
    if (auto it = cache.constFind(key); it != cache.cend()) return *it;

    QIcon icon(new DrawnLater([commandName, muted](QPainter& p, int size) {  // card 56D: drawn when first shown
        const QRectF r(size * 0.06, size * 0.06, size * 0.88, size * 0.88);
        p.setPen(QPen(muted ? QColor(165, 165, 165) : QColor(70, 90, 140), size / 24.0));
        p.setBrush(muted ? QColor(236, 236, 236) : QColor(214, 224, 245));
        p.drawRoundedRect(r, size * 0.16, size * 0.16);
        QFont f;
        const QString text = initials(commandName);
        f.setPixelSize(int(size * (text.size() >= 3 ? 0.30 : 0.38)));
        f.setBold(true);
        p.setFont(f);
        p.setPen(muted ? QColor(150, 150, 150) : QColor(40, 55, 100));
        p.drawText(r, Qt::AlignCenter, text);
    }));
    cache.insert(key, icon);
    return icon;
}

// Roadmap 15, item 5: an icon's text names its font as a list ("Helvetica, Arial"). The SVG drawing takes the whole
// list for one family's name, finds no such family, and the first such icon drawn had every family's other names read
// from the system to look for it (51 ms in the window's first picture; Qt says so). The list is cut to its first name.
static QByteArray oneFamily(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QByteArray svg = f.readAll();
    static const QByteArray key = QByteArrayLiteral("font-family=\"");
    for (qsizetype at = svg.indexOf(key); at >= 0; at = svg.indexOf(key, at + 1)) {
        const qsizetype from = at + key.size(), to = svg.indexOf('"', from);
        if (to < 0) break;
        const qsizetype comma = svg.indexOf(',', from);
        if (comma > from && comma < to) svg.remove(comma, to - comma);
    }
    return svg;
}

QIcon drawnLater(std::function<void(QPainter&, int)> draw)
{
    return QIcon(new DrawnLater(std::move(draw)));
}

bool hasArtwork(const QString& commandId)
{
    return QFile::exists(QStringLiteral(":/assets/icons/%1.svg").arg(commandId));
}

QIcon forCommand(const QString& commandId, const QString& commandName, bool implemented)
{
    if (!implemented || !hasArtwork(commandId)) return make(commandName, !implemented);
    static QHash<QString, QIcon> cache;
    if (auto it = cache.constFind(commandId); it != cache.cend()) return *it;
    const QString path = QStringLiteral(":/assets/icons/%1.svg").arg(commandId);
    QIcon icon(new DrawnLater([path](QPainter& p, int size) {  // card 56D: drawn when first shown, at its size
        QSvgRenderer svg(oneFamily(path));
        svg.render(&p, QRectF(0, 0, size, size));
    }));
    cache.insert(commandId, icon);
    return icon;
}

}  // namespace PlaceholderIcon
