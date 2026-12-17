// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-RENDER (docs/commands/render_window.md): the render window's web view on the Mac (RenderWebView.h).
// WKWebView in a Qt window (QWindow::fromWinId + QWidget::createWindowContainer); files through the URL scheme
// sophicfire-render, read off the main thread; JavaScript through callAsyncJavaScript; messages back through "sf".
// Built as Objective-C++ with ARC (CMakeLists.txt, as UpdateCheckSparkle.mm).
#import <AVFoundation/AVFoundation.h>
#import <Cocoa/Cocoa.h>
#import <CoreVideo/CoreVideo.h>
#import <WebKit/WebKit.h>

#include "RenderWebView.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QThread>
#include <QWidget>
#include <QWindow>

@interface SFRenderSchemeHandler : NSObject <WKURLSchemeHandler>
@property(nonatomic, assign) RenderWebView::Resolver* resolver;
@property(nonatomic, strong) NSMutableSet* live;
@end

@implementation SFRenderSchemeHandler
- (instancetype)init
{
    if ((self = [super init])) _live = [NSMutableSet set];
    return self;
}

- (void)respond:(id<WKURLSchemeTask>)task url:(NSURL*)url status:(NSInteger)status mime:(NSString*)mime data:(NSData*)data
{
    if (![self.live containsObject:task]) return;  // stopped meanwhile
    [self.live removeObject:task];
    NSDictionary* headers = @{
        @"Content-Type" : mime,
        @"Content-Length" : [NSString stringWithFormat:@"%lu", (unsigned long)data.length],
        @"Cache-Control" : @"no-store",
        @"Access-Control-Allow-Origin" : @"*",
    };
    NSHTTPURLResponse* response = [[NSHTTPURLResponse alloc] initWithURL:url statusCode:status HTTPVersion:@"HTTP/1.1" headerFields:headers];
    @try {
        [task didReceiveResponse:response];
        [task didReceiveData:data];
        [task didFinish];
    } @catch (NSException*) {
        // The page went away while the file was read.
    }
}

- (void)webView:(WKWebView*)webView startURLSchemeTask:(id<WKURLSchemeTask>)task
{
    [self.live addObject:task];
    NSURL* url = task.request.URL;
    const QString path = QString::fromNSString(url.path.length ? url.path : @"/");
    RenderWebView::Resource r;
    if (self.resolver && *self.resolver) r = (*self.resolver)(path);
    NSString* mime = r.mime.isEmpty() ? @"application/octet-stream" : r.mime.toNSString();
    if (!r.found) {
        [self respond:task url:url status:404 mime:@"text/plain" data:[@"not found" dataUsingEncoding:NSUTF8StringEncoding]];
        return;
    }
    if (!r.file.isEmpty()) {
        NSString* file = r.file.toNSString();
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            NSData* data = [NSData dataWithContentsOfFile:file];
            dispatch_async(dispatch_get_main_queue(), ^{
                if (data) [self respond:task url:url status:200 mime:mime data:data];
                else [self respond:task url:url status:404 mime:@"text/plain" data:[@"not found" dataUsingEncoding:NSUTF8StringEncoding]];
            });
        });
        return;
    }
    [self respond:task url:url status:200 mime:mime data:[NSData dataWithBytes:r.data.constData() length:NSUInteger(r.data.size())]];
}

- (void)webView:(WKWebView*)webView stopURLSchemeTask:(id<WKURLSchemeTask>)task
{
    [self.live removeObject:task];
}
@end

@interface SFRenderMessages : NSObject <WKScriptMessageHandler>
@property(nonatomic, assign) RenderWebView* owner;
@end

@implementation SFRenderMessages
- (void)userContentController:(WKUserContentController*)controller didReceiveScriptMessage:(WKScriptMessage*)message
{
    if (!self.owner) return;
    if ([message.body isKindOfClass:[NSString class]]) emit self.owner->message(QString::fromNSString((NSString*)message.body));
}
@end

struct RenderWebView::Impl {
    Resolver resolver;
    SFRenderSchemeHandler* scheme = nil;
    SFRenderMessages* messages = nil;
    WKWebView* view = nil;
    QPointer<QWidget> container;
};

RenderWebView::RenderWebView(Resolver resolver, QObject* parent)
    : QObject(parent), d(std::make_unique<Impl>())
{
    d->resolver = std::move(resolver);
    d->scheme = [[SFRenderSchemeHandler alloc] init];
    d->scheme.resolver = &d->resolver;
    d->messages = [[SFRenderMessages alloc] init];
    d->messages.owner = this;
    WKWebViewConfiguration* cfg = [[WKWebViewConfiguration alloc] init];
    [cfg setURLSchemeHandler:d->scheme forURLScheme:@"sophicfire-render"];
    [cfg.userContentController addScriptMessageHandler:d->messages name:@"sf"];
    d->view = [[WKWebView alloc] initWithFrame:NSMakeRect(0, 0, 1280, 760) configuration:cfg];
    if (!qEnvironmentVariableIsEmpty("DNURBS_RENDER_INSPECT")) {
        if (@available(macOS 13.3, *)) d->view.inspectable = YES;  // Safari's Develop menu, for working on the page
    }
}

RenderWebView::~RenderWebView()
{
    d->scheme.resolver = nullptr;
    d->messages.owner = nullptr;
    [d->view stopLoading];
    [d->view.configuration.userContentController removeScriptMessageHandlerForName:@"sf"];
    if (d->container) {
        d->container->setParent(nullptr);
        delete d->container;
    }
    [d->view removeFromSuperview];
    d->view = nil;
}

bool RenderWebView::available() { return true; }

QString RenderWebView::unavailableText() { return {}; }

QWidget* RenderWebView::widget(QWidget* parent)
{
    if (!d->container) {
        QWindow* w = QWindow::fromWinId(WId((__bridge void*)d->view));
        d->container = QWidget::createWindowContainer(w, parent);
        d->container->setFocusPolicy(Qt::StrongFocus);
        d->container->setMinimumSize(160, 120);
    }
    return d->container;
}

void RenderWebView::focusPage()
{
    if (d->container) {
        d->container->window()->activateWindow();
        d->container->setFocus(Qt::OtherFocusReason);
    }
    NSWindow* w = d->view.window;
    if (w) {
        [w makeKeyWindow];
        [w makeFirstResponder:d->view];
    }
}

void RenderWebView::load(const QString& path)
{
    NSURL* url = [NSURL URLWithString:(QStringLiteral("sophicfire-render://sf") + path).toNSString()];
    [d->view loadRequest:[NSURLRequest requestWithURL:url]];
}

void RenderWebView::call(const QString& body, std::function<void(const QString&, const QString&)> done)
{
    const QString js = QStringLiteral("const __r = await (async () => {\n") + body +
                       QStringLiteral("\n})();\nreturn JSON.stringify(__r === undefined ? null : __r);");
    QPointer<RenderWebView> self(this);
    auto cb = std::make_shared<std::function<void(const QString&, const QString&)>>(std::move(done));
    [d->view callAsyncJavaScript:js.toNSString()
                       arguments:nil
                         inFrame:nil
                  inContentWorld:WKContentWorld.pageWorld
               completionHandler:^(id result, NSError* error) {
                   if (!self) return;
                   if (error) {
                       NSString* m = error.userInfo[@"WKJavaScriptExceptionMessage"];
                       NSNumber* line = error.userInfo[@"WKJavaScriptExceptionLineNumber"];
                       QString why = QString::fromNSString(m ? m : error.localizedDescription);
                       if (line && line.intValue > 0 && m) why += QStringLiteral(" (line %1)").arg(line.intValue);
                       (*cb)(QString(), why.isEmpty() ? QStringLiteral("JavaScript failed") : why);
                       return;
                   }
                   if ([result isKindOfClass:[NSString class]]) (*cb)(QString::fromNSString((NSString*)result), QString());
                   else (*cb)(QStringLiteral("null"), QString());
               }];
}

// ---------------------------------------------------------------- the video
struct RenderVideoWriter::Impl {
    AVAssetWriter* writer = nil;
    AVAssetWriterInput* input = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
    int width = 0, height = 0, fps = 30;
    QString path;
};

RenderVideoWriter::RenderVideoWriter() : d(std::make_unique<Impl>()) {}

RenderVideoWriter::~RenderVideoWriter()
{
    if (d->writer && d->writer.status == AVAssetWriterStatusWriting) cancel();
}

bool RenderVideoWriter::open(const QString& path, int width, int height, int fps, QString* why)
{
    d->width = std::max(2, width & ~1);
    d->height = std::max(2, height & ~1);
    d->fps = std::max(1, fps);
    d->path = path;
    m_frames = 0;
    if (QFileInfo::exists(path)) QFile::remove(path);
    NSError* err = nil;
    d->writer = [[AVAssetWriter alloc] initWithURL:[NSURL fileURLWithPath:path.toNSString()] fileType:AVFileTypeMPEG4 error:&err];
    if (!d->writer) {
        if (why) *why = QStringLiteral("Cannot write the video %1: %2").arg(path, err ? QString::fromNSString(err.localizedDescription) : QString());
        return false;
    }
    const double bitsPerSecond = std::min(60e6, double(d->width) * d->height * d->fps * 0.2);
    NSDictionary* settings = @{
        AVVideoCodecKey : AVVideoCodecTypeH264,
        AVVideoWidthKey : @(d->width),
        AVVideoHeightKey : @(d->height),
        AVVideoCompressionPropertiesKey : @{AVVideoAverageBitRateKey : @(bitsPerSecond), AVVideoMaxKeyFrameIntervalKey : @(d->fps * 2),
                                             AVVideoProfileLevelKey : AVVideoProfileLevelH264HighAutoLevel},
    };
    d->input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
    d->input.expectsMediaDataInRealTime = NO;
    NSDictionary* attrs = @{
        (NSString*)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
        (NSString*)kCVPixelBufferWidthKey : @(d->width),
        (NSString*)kCVPixelBufferHeightKey : @(d->height),
    };
    d->adaptor = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:d->input sourcePixelBufferAttributes:attrs];
    if (![d->writer canAddInput:d->input]) {
        if (why) *why = QStringLiteral("Cannot write H.264 video at %1 x %2.").arg(d->width).arg(d->height);
        return false;
    }
    [d->writer addInput:d->input];
    if (![d->writer startWriting]) {
        if (why) *why = QStringLiteral("Cannot start the video: %1").arg(QString::fromNSString(d->writer.error.localizedDescription));
        return false;
    }
    [d->writer startSessionAtSourceTime:kCMTimeZero];
    return true;
}

bool RenderVideoWriter::add(const QImage& frame, QString* why)
{
    if (!d->writer || d->writer.status != AVAssetWriterStatusWriting) {
        if (why) *why = QStringLiteral("The video is not open.");
        return false;
    }
    QImage img = frame.size() == QSize(d->width, d->height) ? frame : frame.scaled(d->width, d->height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    img = img.convertToFormat(QImage::Format_ARGB32);  // B, G, R, A in memory on the Mac
    for (int waited = 0; !d->input.readyForMoreMediaData; ++waited) {
        if (waited > 20000) {
            if (why) *why = QStringLiteral("The video encoder stopped taking frames.");
            return false;
        }
        QThread::usleep(500);
    }
    CVPixelBufferRef buffer = nullptr;
    if (CVPixelBufferPoolCreatePixelBuffer(nullptr, d->adaptor.pixelBufferPool, &buffer) != kCVReturnSuccess || !buffer) {
        if (why) *why = QStringLiteral("No memory for a video frame.");
        return false;
    }
    CVPixelBufferLockBaseAddress(buffer, 0);
    auto* dst = static_cast<unsigned char*>(CVPixelBufferGetBaseAddress(buffer));
    const size_t stride = CVPixelBufferGetBytesPerRow(buffer);
    for (int y = 0; y < d->height; ++y) memcpy(dst + size_t(y) * stride, img.constScanLine(y), size_t(d->width) * 4);
    CVPixelBufferUnlockBaseAddress(buffer, 0);
    const BOOL ok = [d->adaptor appendPixelBuffer:buffer withPresentationTime:CMTimeMake(m_frames, d->fps)];
    CVPixelBufferRelease(buffer);
    if (!ok) {
        if (why) *why = QStringLiteral("A video frame could not be written: %1").arg(QString::fromNSString(d->writer.error.localizedDescription));
        return false;
    }
    ++m_frames;
    return true;
}

bool RenderVideoWriter::finish(QString* why)
{
    if (!d->writer) return false;
    [d->input markAsFinished];
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [d->writer finishWritingWithCompletionHandler:^{
        dispatch_semaphore_signal(done);
    }];
    dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, int64_t(120) * NSEC_PER_SEC));
    const bool ok = d->writer.status == AVAssetWriterStatusCompleted;
    if (!ok && why) *why = QStringLiteral("The video could not be finished: %1").arg(QString::fromNSString(d->writer.error.localizedDescription));
    d->writer = nil;
    d->input = nil;
    d->adaptor = nil;
    return ok;
}

void RenderVideoWriter::cancel()
{
    if (d->writer) [d->writer cancelWriting];
    d->writer = nil;
    d->input = nil;
    d->adaptor = nil;
    if (!d->path.isEmpty()) QFile::remove(d->path);
}
