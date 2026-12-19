// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-RENDER (docs/commands/render_window.md): the system web view the render window runs three.js in. On the
// Mac it is WebKit's WKWebView put in a Qt window (RenderWebViewMac.mm), every file read through the app's own URL
// scheme sophicfire-render://sf/ (a WKURLSchemeHandler; no file:// and no long script strings), JavaScript called with
// callAsyncJavaScript, messages back through a WKScriptMessageHandler named "sf". On Windows it is Microsoft's WebView2
// (RenderWebViewWin.cpp: the page from https://sophicfire-render.invalid/, answered by the app; messages through
// window.chrome.webview). Elsewhere (RenderWebViewOther.cpp) there is none yet: available() is false and the window
// shows one line.
//
// Also the video writer (AVFoundation's AVAssetWriter on the Mac, Media Foundation on Windows; H.264 in .mp4) for the window's frame-by-frame recording.

#include <QImage>
#include <QKeySequence>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>

class QWidget;

class RenderWebView : public QObject {
    Q_OBJECT
public:
    // One file asked for by the page: its bytes (`data`), or a file on disk to read (`file`), and its type.
    struct Resource {
        bool found = false;
        QByteArray data;
        QString file;
        QString mime;
    };
    // Called on the main thread with the URL's path ("/app/three/build/three.module.js") and query.
    using Resolver = std::function<Resource(const QString& path)>;

    explicit RenderWebView(Resolver resolver, QObject* parent = nullptr);
    ~RenderWebView() override;
    static bool available();          // false where there is no system web view to use yet
    static QString unavailableText();  // the one line said instead

    // The widget to put in a layout (made once; the web view inside it on the Mac).
    QWidget* widget(QWidget* parent);
    // Loads sophicfire-render://sf<path>.
    void load(const QString& path);
    // Runs `body`, the body of an async JavaScript function (it may await; what it returns is the answer), and gives
    // done() its result as JSON text, or an error. Called back on the main thread.
    void call(const QString& body, std::function<void(const QString& json, const QString& error)> done);
    // Card THREE-PLAY: the keyboard to the page (the web view made the window's first responder, the window active).
    void focusPage();

signals:
    void message(const QString& json);  // window.webkit.messageHandlers.sf.postMessage(text)
    // Ctrl+Z, Ctrl+Shift+Z, Ctrl+Y or Ctrl+S pressed in the page, on Windows: WebView2 keeps the keys it has the focus for
    // (on the Mac they reach the menu bar by themselves).
    void shortcut(const QKeySequence& keys);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

// Frames written one by one as an H.264 .mp4 (the Mac's AVAssetWriter). Elsewhere open() says why it cannot.
class RenderVideoWriter {
public:
    RenderVideoWriter();
    ~RenderVideoWriter();
    // `width` and `height` are made even. False and `why` when it cannot write there.
    bool open(const QString& path, int width, int height, int fps, QString* why);
    bool add(const QImage& frame, QString* why);  // the next frame (scaled to the size when it differs)
    bool finish(QString* why);                    // the file finished; false when it went wrong
    void cancel();                                // stopped, the file removed
    int frames() const { return m_frames; }

private:
    struct Impl;
    std::unique_ptr<Impl> d;
    int m_frames = 0;
};
