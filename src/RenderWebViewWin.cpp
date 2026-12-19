// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-RENDER on Windows (docs/commands/render_window.md): the render window's web view (RenderWebView.h) is
// Microsoft's WebView2 (Edge's engine, part of Windows 10 and 11), put in a native Qt widget by its window handle.
// - Files: the page is loaded from https://sophicfire-render.invalid/ and every request to that host is answered by the
//   resolver (WebResourceRequested), never the network (.invalid is a name that does not exist anywhere).
// - JavaScript: ExecuteScript does not wait for promises, so call() runs the body as an async function in the page and the
//   answer comes back as a message "\u0001sfcall:" + {id, ok | error}; other messages go to message().
// - Videos: Media Foundation's sink writer, H.264 in .mp4.
// The loader is WebView2LoaderStatic.lib from Microsoft's WebView2 SDK (DNURBS_WEBVIEW2_DIR, CMakeLists.txt): nothing
// beside the program. Where the WebView2 Runtime is missing, available() is false and the window says so.
#include "RenderWebView.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPointer>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <vector>

#include "Language.h"

// The COM headers below need the words src/core/WindowsNames.h (put before every file by the build) takes away: given
// back for them, taken away again after.
#define IN
#define OUT
#define interface struct
#define small char
#define hyper __int64
#include <windows.h>
#include <ole2.h>
#include <shlwapi.h>
#include <wrl.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#undef IN
#undef OUT
#undef interface
#undef small
#undef hyper

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {

const QString kOrigin = QStringLiteral("https://sophicfire-render.invalid");
const QString kCallTag = QStringLiteral("\u0001sfcall:");

std::wstring wide(const QString& s) { return s.toStdWString(); }

QString taken(LPWSTR s)  // a string WebView2 gave us, freed
{
    if (!s) return {};
    QString r = QString::fromWCharArray(s);
    CoTaskMemFree(s);
    return r;
}

QString runtimeVersion()
{
    LPWSTR v = nullptr;
    if (FAILED(GetAvailableCoreWebView2BrowserVersionString(nullptr, &v))) return {};
    return taken(v);
}

QString jsString(const QString& s)
{
    return QString::fromUtf8(QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
}

using Done = std::function<void(const QString& json, const QString& error)>;

}  // namespace

// The host widget's size, visibility and window handle followed by the WebView2 controller.
class RenderWebViewHostFilter : public QObject {
public:
    std::function<void(QEvent::Type)> changed;
    bool eventFilter(QObject* o, QEvent* e) override
    {
        switch (e->type()) {
        case QEvent::Resize:
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::Move:
        case QEvent::WinIdChange:
            if (changed) changed(e->type());
            break;
        default:
            break;
        }
        return QObject::eventFilter(o, e);
    }
};

struct RenderWebView::Impl {
    RenderWebView* self = nullptr;
    Resolver resolver;
    std::shared_ptr<int> life = std::make_shared<int>(0);  // callbacks after the view is gone find it expired
    QPointer<QWidget> host;
    QPointer<QLabel> note;
    RenderWebViewHostFilter filter;
    ComPtr<ICoreWebView2Environment> env;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    bool starting = false;
    QString failure;  // set when WebView2 could not start
    QString pendingLoad;
    std::vector<std::pair<QString, Done>> pendingCalls;
    QHash<quint64, Done> calls;
    quint64 nextCall = 1;

    void fail(const QString& why)
    {
        failure = why;
        if (host && !note) {
            note = new QLabel(why, host);
            note->setAlignment(Qt::AlignCenter);
            note->setWordWrap(true);
            auto* lay = new QVBoxLayout(host);
            lay->addWidget(note);
        }
        auto waiting = std::move(pendingCalls);
        pendingCalls.clear();
        for (auto& c : waiting)
            if (c.second) c.second(QString(), why);
        failCalls(why);
    }

    void failCalls(const QString& why)
    {
        const auto all = calls;
        calls.clear();
        for (const Done& done : all)
            if (done) done(QString(), why);
    }

    void fit()
    {
        if (!controller || !host) return;
        const qreal dpr = host->devicePixelRatioF();
        RECT r{0, 0, LONG(host->width() * dpr + 0.5), LONG(host->height() * dpr + 0.5)};
        controller->put_Bounds(r);
        controller->put_IsVisible(host->isVisible() ? TRUE : FALSE);
        controller->NotifyParentWindowPositionChanged();
    }

    void start()
    {
        if (starting || controller || !failure.isEmpty() || !host) return;
        starting = true;
        auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        // Without a graphics card (the cloud's test machines) WebGL needs Chromium's software renderer, which it no
        // longer starts by itself.
        // DNURBS_RENDER_SOFTWARE=webgpu: WebGPU too (an environment scene, slowly), on
        // Windows's own software Direct3D 12 (WARP), which Chromium otherwise passes over.
        // With a graphics card: the fast one of a machine that has two (Chromium does not read WebGPU's powerPreference on
        // Windows and would take the one that saves power).
        const QByteArray software = qgetenv("DNURBS_RENDER_SOFTWARE");
        options->put_AdditionalBrowserArguments(software.isEmpty()     ? L"--force_high_performance_gpu"
                                                : software == "webgpu" ? L"--enable-unsafe-swiftshader --enable-unsafe-webgpu --ignore-gpu-blocklist"
                                                                       : L"--enable-unsafe-swiftshader");
        QString data = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        if (data.isEmpty()) data = QDir::tempPath() + QStringLiteral("/Sophicfire");
        data += QStringLiteral("/WebView2");
        QDir().mkpath(data);
        std::weak_ptr<int> alive = life;
        const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
            nullptr, wide(QDir::toNativeSeparators(data)).c_str(), options.Get(),
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([this, alive](HRESULT r, ICoreWebView2Environment* e) -> HRESULT {
                if (alive.expired()) return S_OK;
                if (FAILED(r) || !e) {
                    starting = false;
                    fail(RenderWebView::unavailableText());
                    return S_OK;
                }
                env = e;
                if (!host) return S_OK;
                const HRESULT hc = env->CreateCoreWebView2Controller(
                    HWND(host->winId()),
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([this, alive](HRESULT r2, ICoreWebView2Controller* c) -> HRESULT {
                        if (alive.expired()) return S_OK;
                        starting = false;
                        if (FAILED(r2) || !c) {
                            fail(qtr("The render window could not start Microsoft Edge WebView2 (error %1).").arg(QString::number(quint32(r2), 16)));
                            return S_OK;
                        }
                        controller = c;
                        controller->get_CoreWebView2(&view);
                        ready();
                        return S_OK;
                    }).Get());
                if (FAILED(hc)) {
                    starting = false;
                    fail(qtr("The render window could not start Microsoft Edge WebView2 (error %1).").arg(QString::number(quint32(hc), 16)));
                }
                return S_OK;
            }).Get());
        if (FAILED(hr)) {
            starting = false;
            fail(RenderWebView::unavailableText());
        }
    }

    void ready()
    {
        std::weak_ptr<int> alive = life;
        ComPtr<ICoreWebView2Settings> settings;
        if (SUCCEEDED(view->get_Settings(&settings)) && settings) {
            const bool inspect = !qEnvironmentVariableIsEmpty("DNURBS_RENDER_INSPECT");
            settings->put_AreDevToolsEnabled(inspect ? TRUE : FALSE);
            settings->put_AreDefaultContextMenusEnabled(inspect ? TRUE : FALSE);
            settings->put_IsStatusBarEnabled(FALSE);
            settings->put_IsZoomControlEnabled(FALSE);
            settings->put_IsBuiltInErrorPageEnabled(FALSE);
            ComPtr<ICoreWebView2Settings3> s3;
            if (SUCCEEDED(settings.As(&s3)) && s3) s3->put_AreBrowserAcceleratorKeysEnabled(inspect ? TRUE : FALSE);  // no F5, Ctrl+P ...
        }
        view->AddWebResourceRequestedFilter(wide(kOrigin + QStringLiteral("/*")).c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        EventRegistrationToken token{};
        view->add_WebResourceRequested(
            Callback<ICoreWebView2WebResourceRequestedEventHandler>([this, alive](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                if (alive.expired()) return S_OK;
                answer(args);
                return S_OK;
            }).Get(),
            &token);
        view->add_WebMessageReceived(
            Callback<ICoreWebView2WebMessageReceivedEventHandler>([this, alive](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                if (alive.expired()) return S_OK;
                LPWSTR s = nullptr;
                if (FAILED(args->TryGetWebMessageAsString(&s))) return S_OK;
                received(taken(s));
                return S_OK;
            }).Get(),
            &token);
        view->add_NavigationStarting(
            Callback<ICoreWebView2NavigationStartingEventHandler>([this, alive](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                if (alive.expired()) return S_OK;
                LPWSTR u = nullptr;
                args->get_Uri(&u);
                const QString url = taken(u);
                if (!url.startsWith(kOrigin + QLatin1Char('/'))) args->put_Cancel(TRUE);  // the page only, never elsewhere
                else failCalls(QStringLiteral("The page was loaded again."));
                return S_OK;
            }).Get(),
            &token);
        view->add_NewWindowRequested(
            Callback<ICoreWebView2NewWindowRequestedEventHandler>([](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                args->put_Handled(TRUE);  // no pop-up windows
                return S_OK;
            }).Get(),
            &token);
        controller->add_AcceleratorKeyPressed(
            Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>([this, alive](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) -> HRESULT {
                if (alive.expired()) return S_OK;
                COREWEBVIEW2_KEY_EVENT_KIND kind{};
                UINT key = 0;
                args->get_KeyEventKind(&kind);
                args->get_VirtualKey(&key);
                const bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
                if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN || !ctrl || alt) return S_OK;
                if (key != 'Z' && (shift || (key != 'Y' && key != 'S'))) return S_OK;
                args->put_Handled(TRUE);
                const QKeySequence keys(int(Qt::CTRL) | (shift ? int(Qt::SHIFT) : 0) | int(key));
                // after this handler: what the keys do may ask something of the page, which waits for it
                QMetaObject::invokeMethod(self, [this, alive, keys] { if (!alive.expired()) emit self->shortcut(keys); }, Qt::QueuedConnection);
                return S_OK;
            }).Get(),
            &token);
        fit();
        if (!pendingLoad.isEmpty()) {
            view->Navigate(wide(kOrigin + pendingLoad).c_str());
            pendingLoad.clear();
        }
        auto waiting = std::move(pendingCalls);
        pendingCalls.clear();
        for (auto& c : waiting) run(c.first, std::move(c.second));
    }

    void answer(ICoreWebView2WebResourceRequestedEventArgs* args)
    {
        ComPtr<ICoreWebView2WebResourceRequest> req;
        if (FAILED(args->get_Request(&req)) || !req) return;
        LPWSTR u = nullptr;
        req->get_Uri(&u);
        const QUrl url(taken(u));
        QString path = url.path(QUrl::FullyDecoded);
        if (path.isEmpty()) path = QStringLiteral("/");
        Resource r;
        if (resolver) r = resolver(path);
        QByteArray bytes;
        int status = 200;
        if (!r.found) status = 404;
        else if (!r.file.isEmpty()) {
            QFile f(r.file);
            if (f.open(QIODevice::ReadOnly)) bytes = f.readAll();
            else status = 404;
        } else bytes = r.data;
        QString mime = r.mime.isEmpty() ? QStringLiteral("application/octet-stream") : r.mime;
        if (status != 200) {
            bytes = "not found";
            mime = QStringLiteral("text/plain");
        }
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.constData()), UINT(bytes.size())));
        const QString headers = QStringLiteral("Content-Type: %1\r\nCache-Control: no-store\r\nAccess-Control-Allow-Origin: *").arg(mime);
        ComPtr<ICoreWebView2WebResourceResponse> response;
        if (SUCCEEDED(env->CreateWebResourceResponse(stream.Get(), status, status == 200 ? L"OK" : L"Not Found", wide(headers).c_str(), &response)))
            args->put_Response(response.Get());
    }

    void received(const QString& text)
    {
        if (!text.startsWith(kCallTag)) {
            emit self->message(text);
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(text.mid(kCallTag.size()).toUtf8()).object();
        const quint64 id = quint64(o.value(QStringLiteral("id")).toDouble());
        const Done done = calls.take(id);
        if (!done) return;
        if (o.contains(QStringLiteral("error"))) {
            const QString why = o.value(QStringLiteral("error")).toString();
            done(QString(), why.isEmpty() ? QStringLiteral("JavaScript failed") : why);
        } else
            done(o.value(QStringLiteral("ok")).toString(QStringLiteral("null")), QString());
    }

    void run(const QString& body, Done done)
    {
        const quint64 id = nextCall++;
        calls.insert(id, std::move(done));
        // The body is made a function inside the page, so a mistake in it is reported like any other error.
        const QString js = QStringLiteral(
                               "(async () => {\n"
                               "  const __post = (o) => window.chrome.webview.postMessage(%1 + JSON.stringify(o));\n"
                               "  try {\n"
                               "    const __F = Object.getPrototypeOf(async function () {}).constructor;\n"
                               "    const __r = await (new __F(%2))();\n"
                               "    __post({ id: %3, ok: JSON.stringify(__r === undefined ? null : __r) });\n"
                               "  } catch (e) {\n"
                               "    __post({ id: %3, error: (e && e.name && e.message) ? e.name + ': ' + e.message : String(e) });\n"
                               "  }\n"
                               "})();")
                               .arg(jsString(kCallTag), jsString(body), QString::number(id));
        std::weak_ptr<int> alive = life;
        view->ExecuteScript(wide(js).c_str(), Callback<ICoreWebView2ExecuteScriptCompletedHandler>([this, alive, id](HRESULT hr, LPCWSTR) -> HRESULT {
                                                  if (alive.expired() || SUCCEEDED(hr)) return S_OK;
                                                  const Done done = calls.take(id);
                                                  if (done) done(QString(), QStringLiteral("JavaScript failed (error %1)").arg(QString::number(quint32(hr), 16)));
                                                  return S_OK;
                                              }).Get());
    }
};

RenderWebView::RenderWebView(Resolver resolver, QObject* parent) : QObject(parent), d(std::make_unique<Impl>())
{
    d->self = this;
    d->resolver = std::move(resolver);
    d->filter.changed = [this](QEvent::Type t) {
        if (t == QEvent::WinIdChange && d->controller && d->host) d->controller->put_ParentWindow(HWND(d->host->winId()));
        d->fit();
    };
}

RenderWebView::~RenderWebView()
{
    d->life.reset();
    d->failCalls(QStringLiteral("The render window closed."));
    if (d->controller) d->controller->Close();
    d->view.Reset();
    d->controller.Reset();
    d->env.Reset();
    if (d->host) {
        d->host->removeEventFilter(&d->filter);
        d->host->setParent(nullptr);
        delete d->host;
    }
}

bool RenderWebView::available() { return !runtimeVersion().isEmpty(); }

QString RenderWebView::unavailableText()
{
    return qtr("The render window needs Microsoft Edge WebView2 Runtime, which this copy of Windows does not have: install it from "
               "Microsoft's website, then start Sophicfire again.");
}

QWidget* RenderWebView::widget(QWidget* parent)
{
    if (!d->host) {
        d->host = new QWidget(parent);
        d->host->setAttribute(Qt::WA_NativeWindow);
        d->host->setAttribute(Qt::WA_NoSystemBackground);
        d->host->setFocusPolicy(Qt::StrongFocus);
        d->host->setMinimumSize(160, 120);
        d->host->installEventFilter(&d->filter);
        if (!available()) d->fail(unavailableText());
        else d->start();
    }
    return d->host;
}

void RenderWebView::load(const QString& path)
{
    if (!d->view) {
        d->pendingLoad = path;
        d->start();
        return;
    }
    d->view->Navigate(wide(kOrigin + path).c_str());
}

void RenderWebView::call(const QString& body, std::function<void(const QString&, const QString&)> done)
{
    if (!d->failure.isEmpty()) {
        if (done) done(QString(), d->failure);
        return;
    }
    if (!d->view) {
        d->pendingCalls.emplace_back(body, std::move(done));
        d->start();
        return;
    }
    d->run(body, std::move(done));
}

void RenderWebView::focusPage()
{
    if (d->host) {
        d->host->window()->activateWindow();
        d->host->setFocus(Qt::OtherFocusReason);
    }
    if (d->controller) d->controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

// ---------------------------------------------------------------- the video
struct RenderVideoWriter::Impl {
    ComPtr<IMFSinkWriter> writer;
    DWORD stream = 0;
    int width = 0, height = 0, fps = 30;
    QString path;
    bool started = false;  // MFStartup called
};

RenderVideoWriter::RenderVideoWriter() : d(std::make_unique<Impl>()) {}

RenderVideoWriter::~RenderVideoWriter()
{
    if (d->writer) cancel();
    if (d->started) MFShutdown();
}

bool RenderVideoWriter::open(const QString& path, int width, int height, int fps, QString* why)
{
    d->width = std::max(2, width & ~1);
    d->height = std::max(2, height & ~1);
    d->fps = std::max(1, fps);
    d->path = path;
    m_frames = 0;
    if (QFile::exists(path)) QFile::remove(path);
    auto failed = [&](const QString& what, HRESULT hr) {
        if (why) *why = QStringLiteral("%1 (error %2)").arg(what, QString::number(quint32(hr), 16));
        d->writer.Reset();
        return false;
    };
    HRESULT hr = S_OK;
    if (!d->started) {
        hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
        if (FAILED(hr)) return failed(qtr("This copy of Windows cannot write videos: it has no Media Foundation."), hr);
        d->started = true;
    }
    ComPtr<IMFAttributes> attrs;
    MFCreateAttributes(&attrs, 1);
    attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    hr = MFCreateSinkWriterFromURL(wide(QDir::toNativeSeparators(path)).c_str(), nullptr, attrs.Get(), &d->writer);
    if (FAILED(hr)) return failed(QStringLiteral("Cannot write the video %1").arg(path), hr);
    const UINT32 bitrate = UINT32(std::min(60e6, double(d->width) * d->height * d->fps * 0.2));
    ComPtr<IMFMediaType> out;
    MFCreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
    out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, UINT32(d->width), UINT32(d->height));
    MFSetAttributeRatio(out.Get(), MF_MT_FRAME_RATE, UINT32(d->fps), 1);
    MFSetAttributeRatio(out.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    hr = d->writer->AddStream(out.Get(), &d->stream);
    if (FAILED(hr)) return failed(QStringLiteral("Cannot write H.264 video at %1 x %2").arg(d->width).arg(d->height), hr);
    ComPtr<IMFMediaType> in;
    MFCreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    in->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(d->width * 4));  // rows from the top
    MFSetAttributeSize(in.Get(), MF_MT_FRAME_SIZE, UINT32(d->width), UINT32(d->height));
    MFSetAttributeRatio(in.Get(), MF_MT_FRAME_RATE, UINT32(d->fps), 1);
    MFSetAttributeRatio(in.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    hr = d->writer->SetInputMediaType(d->stream, in.Get(), nullptr);
    if (FAILED(hr)) return failed(QStringLiteral("Cannot write H.264 video at %1 x %2").arg(d->width).arg(d->height), hr);
    hr = d->writer->BeginWriting();
    if (FAILED(hr)) return failed(QStringLiteral("Cannot start the video"), hr);
    return true;
}

bool RenderVideoWriter::add(const QImage& frame, QString* why)
{
    if (!d->writer) {
        if (why) *why = QStringLiteral("The video is not open.");
        return false;
    }
    QImage img = frame.size() == QSize(d->width, d->height) ? frame : frame.scaled(d->width, d->height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    img = img.convertToFormat(QImage::Format_RGB32);  // B, G, R, x in memory: Media Foundation's RGB32
    const DWORD size = DWORD(d->width) * DWORD(d->height) * 4;
    ComPtr<IMFMediaBuffer> buffer;
    HRESULT hr = MFCreateMemoryBuffer(size, &buffer);
    BYTE* dst = nullptr;
    if (SUCCEEDED(hr)) hr = buffer->Lock(&dst, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        hr = MFCopyImage(dst, LONG(d->width * 4), img.constBits(), LONG(img.bytesPerLine()), DWORD(d->width * 4), DWORD(d->height));
        buffer->Unlock();
    }
    if (SUCCEEDED(hr)) hr = buffer->SetCurrentLength(size);
    ComPtr<IMFSample> sample;
    if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer.Get());
    const LONGLONG tick = 10'000'000LL / d->fps;
    if (SUCCEEDED(hr)) hr = sample->SetSampleTime(LONGLONG(m_frames) * tick);
    if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(tick);
    if (SUCCEEDED(hr)) hr = d->writer->WriteSample(d->stream, sample.Get());
    if (FAILED(hr)) {
        if (why) *why = QStringLiteral("A video frame could not be written (error %1).").arg(QString::number(quint32(hr), 16));
        return false;
    }
    ++m_frames;
    return true;
}

bool RenderVideoWriter::finish(QString* why)
{
    if (!d->writer) return false;
    const HRESULT hr = d->writer->Finalize();
    d->writer.Reset();
    if (FAILED(hr) && why) *why = QStringLiteral("The video could not be finished (error %1).").arg(QString::number(quint32(hr), 16));
    return SUCCEEDED(hr);
}

void RenderVideoWriter::cancel()
{
    d->writer.Reset();
    if (!d->path.isEmpty()) QFile::remove(d->path);
}
