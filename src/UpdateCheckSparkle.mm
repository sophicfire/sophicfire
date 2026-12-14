// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card RELEASE (docs/commands/release.md, section "Sparkle"): dn::update with Sparkle 2. Compiled only with
// Sparkle.framework in third_party/Sparkle; its public API only (SPUStandardUpdaterController, SPUUpdaterDelegate).
#include "UpdateCheck.h"

#import <Sparkle/Sparkle.h>


@interface DnUpdateDelegate : NSObject <SPUUpdaterDelegate>
@property(nonatomic, copy) NSString* latest;
@property(nonatomic, copy) NSString* notes;
@end

@implementation DnUpdateDelegate
// Only the version goes out: no system profile (Info.plist also has SUEnableSystemProfiling = NO).
- (NSArray<NSDictionary<NSString*, NSString*>*>*)feedParametersForUpdater:(SPUUpdater*)updater sendingSystemProfile:(BOOL)sendingProfile
{
    return @[];
}
- (void)updater:(SPUUpdater*)updater didFindValidUpdate:(SUAppcastItem*)item
{
    self.latest = item.displayVersionString;
    self.notes = item.fullReleaseNotesURL.absoluteString ?: item.releaseNotesURL.absoluteString;
}
- (void)updaterDidNotFindUpdate:(SPUUpdater*)updater
{
    self.latest = nil;
    self.notes = nil;
}
@end

namespace dn::update {
namespace {
SPUStandardUpdaterController* g_controller = nil;
DnUpdateDelegate* g_delegate = nil;
}  // namespace

bool configured()
{
    NSBundle* app = NSBundle.mainBundle;
    auto has = [&](NSString* key) {
        NSString* v = [app objectForInfoDictionaryKey:key];
        return [v isKindOfClass:NSString.class] && v.length > 0;
    };
    return has(@"SUFeedURL") && has(@"SUPublicEDKey");
}

void start()
{
    if (g_controller || !configured()) return;
    g_delegate = [[DnUpdateDelegate alloc] init];
    // startingUpdater:YES: Sparkle asks once (second launch) whether to check automatically, then keeps the answer.
    g_controller = [[SPUStandardUpdaterController alloc] initWithStartingUpdater:YES updaterDelegate:g_delegate userDriverDelegate:nil];
    // Never installs on its own: Info.plist has SUAllowsAutomaticUpdates = NO, so a found update is shown and the person decides.
}

bool automaticChecks() { return g_controller && g_controller.updater.automaticallyChecksForUpdates; }

void setAutomaticChecks(bool on)
{
    if (g_controller) g_controller.updater.automaticallyChecksForUpdates = on;
}

void checkNow()
{
    if (g_controller) [g_controller checkForUpdates:nil];
}

QJsonObject stateJson()
{
    QJsonObject o;
    o["automatic"] = automaticChecks();
    o["available"] = g_delegate.latest != nil;
    if (g_delegate.latest) o["latest"] = QString::fromNSString(g_delegate.latest);
    if (g_delegate.notes) o["notes"] = QString::fromNSString(g_delegate.notes);
    return o;
}

}  // namespace dn::update
