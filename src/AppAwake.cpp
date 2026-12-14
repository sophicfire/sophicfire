// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 56B: see AppAwake.h.
#include "AppAwake.h"

#include <QTimer>

#include <cstdlib>

#ifdef __APPLE__
#include <objc/message.h>
#include <objc/runtime.h>
#endif

namespace dn::awake {

namespace {

#ifdef __APPLE__
// NSProcessInfo beginActivityWithOptions:reason: through the Objective-C runtime (no Objective-C source in the project),
// as card 64E did: NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical. The system may still sleep.
void* beginActivity(const char* why)
{
    using Msg0 = void* (*)(void*, SEL);
    using MsgStr = void* (*)(void*, SEL, const char*);
    using MsgAct = void* (*)(void*, SEL, unsigned long long, void*);
    void* info = reinterpret_cast<Msg0>(objc_msgSend)(reinterpret_cast<void*>(objc_getClass("NSProcessInfo")), sel_registerName("processInfo"));
    void* reason = reinterpret_cast<MsgStr>(objc_msgSend)(reinterpret_cast<void*>(objc_getClass("NSString")), sel_registerName("stringWithUTF8String:"), why);
    if (!info || !reason) return nullptr;
    const unsigned long long options = (0x00FFFFFFULL & ~(1ULL << 20)) | 0xFF00000000ULL;
    void* activity = reinterpret_cast<MsgAct>(objc_msgSend)(info, sel_registerName("beginActivityWithOptions:reason:"), options, reason);
    if (activity) reinterpret_cast<Msg0>(objc_msgSend)(activity, sel_registerName("retain"));
    return activity;
}

void endActivity(void* activity)
{
    if (!activity) return;
    using Msg0 = void* (*)(void*, SEL);
    using MsgObj = void (*)(void*, SEL, void*);
    void* info = reinterpret_cast<Msg0>(objc_msgSend)(reinterpret_cast<void*>(objc_getClass("NSProcessInfo")), sel_registerName("processInfo"));
    if (info) reinterpret_cast<MsgObj>(objc_msgSend)(info, sel_registerName("endActivity:"), activity);
    reinterpret_cast<Msg0>(objc_msgSend)(activity, sel_registerName("release"));
}
#else
void* beginActivity(const char*) { return reinterpret_cast<void*>(1); }
void endActivity(void*) {}
#endif

bool g_forLife = false;
void* g_lifeActivity = nullptr;
void* g_touchActivity = nullptr;
QTimer* g_timer = nullptr;

}  // namespace

double graceSeconds()
{
    if (const char* s = std::getenv("DNURBS_AWAKE_GRACE_S")) {
        const double v = std::atof(s);
        if (v > 0) return v;
    }
    return 180;
}

void holdForLife(const char* reason)
{
    if (g_forLife) return;
    g_forLife = true;
    g_lifeActivity = beginActivity(reason);  // held until the process ends
}

void touch()
{
    if (g_forLife) return;
    if (!g_touchActivity) g_touchActivity = beginActivity("Sophicfire: working for an AI client");
    if (!g_timer) {
        g_timer = new QTimer;  // lives as long as the program
        g_timer->setSingleShot(true);
        QObject::connect(g_timer, &QTimer::timeout, [] {
            endActivity(g_touchActivity);
            g_touchActivity = nullptr;
        });
    }
    g_timer->start(int(graceSeconds() * 1000));
}

bool held() { return g_forLife ? g_lifeActivity != nullptr : g_touchActivity != nullptr; }

}  // namespace dn::awake
