// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-RENDER (docs/commands/render_window.md): the render window's web view where there is none yet (Linux, and
// Windows built without WebView2): one line instead of the page; no video. The Mac's is RenderWebViewMac.mm.
#include "RenderWebView.h"

#include <QLabel>
#include <QPointer>

#include "Language.h"

struct RenderWebView::Impl {
    QPointer<QLabel> label;
};

RenderWebView::RenderWebView(Resolver, QObject* parent) : QObject(parent), d(std::make_unique<Impl>()) {}
RenderWebView::~RenderWebView() = default;

bool RenderWebView::available() { return false; }

QString RenderWebView::unavailableText() { return qtr("The render window is not in this build of Sophicfire: it is on Mac and Windows."); }

QWidget* RenderWebView::widget(QWidget* parent)
{
    if (!d->label) {
        d->label = new QLabel(unavailableText(), parent);
        d->label->setAlignment(Qt::AlignCenter);
        d->label->setWordWrap(true);
    }
    return d->label;
}

void RenderWebView::load(const QString&) {}

void RenderWebView::focusPage() {}

void RenderWebView::call(const QString&, std::function<void(const QString&, const QString&)> done)
{
    if (done) done(QString(), unavailableText());
}

struct RenderVideoWriter::Impl {};
RenderVideoWriter::RenderVideoWriter() : d(std::make_unique<Impl>()) {}
RenderVideoWriter::~RenderVideoWriter() = default;
bool RenderVideoWriter::open(const QString&, int, int, int, QString* why)
{
    if (why) *why = RenderWebView::unavailableText();
    return false;
}
bool RenderVideoWriter::add(const QImage&, QString* why)
{
    if (why) *why = RenderWebView::unavailableText();
    return false;
}
bool RenderVideoWriter::finish(QString*) { return false; }
void RenderVideoWriter::cancel() {}
