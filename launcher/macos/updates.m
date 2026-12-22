// Sparkle owns verification, extraction, app replacement and relaunch. RinkSide
// owns the update preference and knows when the embedded game is in use.
#import <Sparkle/Sparkle.h>

extern bool rinkside_update_idle(void);

@interface RinkSideUpdateDelegate : NSObject <SPUUpdaterDelegate>
@end

@implementation RinkSideUpdateDelegate
- (void)resumeWhenIdle:(void (^)(void))resume {
    if (rinkside_update_idle()) {
        resume();
        return;
    }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        [self resumeWhenIdle:resume];
    });
}

- (BOOL)updater:(SPUUpdater *)updater shouldPostponeRelaunchForUpdate:(SUAppcastItem *)item
       untilInvokingBlock:(void (^)(void))resume {
    if (rinkside_update_idle()) return NO;
    [self resumeWhenIdle:resume];
    return YES;
}

- (void)updater:(SPUUpdater *)updater didAbortWithError:(NSError *)error {
    if (error.code != SUNoUpdateError) NSLog(@"RinkSide update failed: %@", error.localizedDescription);
}
@end

static SPUStandardUpdaterController *controller;
static RinkSideUpdateDelegate *delegate;

// Queue actions even when called from the UI thread. Rust may hold the app lock.
void rinkside_updates(bool automatic, bool manual) {
    dispatch_async(dispatch_get_main_queue(), ^{
        BOOL starting = controller == nil;
        if (starting) {
            delegate = [RinkSideUpdateDelegate new];
            controller = [[SPUStandardUpdaterController alloc] initWithStartingUpdater:NO
                updaterDelegate:delegate userDriverDelegate:nil];
            NSError *error = nil;
            if (![controller.updater startUpdater:&error]) {
                NSLog(@"Cannot start RinkSide updater: %@", error.localizedDescription);
                controller = nil;
                return;
            }
        }
        SPUUpdater *updater = controller.updater;
        updater.automaticallyChecksForUpdates = automatic;
        updater.automaticallyDownloadsUpdates = automatic;
        if (manual) [controller checkForUpdates:nil];
        else if (starting && automatic) [updater checkForUpdatesInBackground];
    });
}
