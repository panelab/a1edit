// Sparkle 2 for updater.cpp, loaded from Contents/Frameworks at run time:
// nothing links it, so a development build without the framework starts
// and simply has no updates. bin/package-macos.sh bundles it and writes
// SUPublicEDKey (the key releases are signed with) into Info.plist.

#include <QString>

#import <AppKit/AppKit.h>

// The parts of SPUStandardUpdaterController and SPUUpdater used here.
@protocol A1SparkleController <NSObject>
- (instancetype)initWithStartingUpdater:(BOOL)startUpdater
                        updaterDelegate:(id)updaterDelegate
                     userDriverDelegate:(id)userDriverDelegate;
- (id)updater;
- (void)checkForUpdates:(id)sender;
@end
@protocol A1SparkleUpdater <NSObject>
@property BOOL automaticallyChecksForUpdates;
@end

// SPUUpdaterDelegate: the feed for this Mac's architecture (or
// A1EDIT_UPDATE_FEED), rather than one SUFeedURL for both.
@interface A1SparkleDelegate : NSObject
@property(copy) NSString *feed;
@end
@implementation A1SparkleDelegate
- (NSString *)feedURLStringForUpdater:(id)updater
{
    (void)updater;
    return self.feed;
}
@end

static NSString *frameworkPath()
{
    return [[[NSBundle mainBundle] privateFrameworksPath] stringByAppendingPathComponent:@"Sparkle.framework"];
}

bool a1editSparkleBundled()
{
    return [[NSFileManager defaultManager] fileExistsAtPath:frameworkPath()];
}

// Sparkle keeps its delegate weakly.
static A1SparkleDelegate *g_delegate = nil;
static id g_windowObserver = nil;

// Sparkle's windows opened behind A1Edit's main window ("Ready to Install"
// then waited unseen). Each one, when it first shows, floats over A1Edit's
// windows the way a palette does, and hides while another app is in front.
// It takes no keyboard focus and doesn't bring A1Edit forward: a Return
// meant for another app must never press "Install".
static void floatSparkleWindows(NSBundle *sparkle)
{
    g_windowObserver = [[NSNotificationCenter defaultCenter]
        addObserverForName:NSWindowDidChangeOcclusionStateNotification
                    object:nil
                     queue:[NSOperationQueue mainQueue]
                usingBlock:^(NSNotification *note) {
                    NSWindow *window = note.object;
                    if (![window isKindOfClass:[NSWindow class]] || !window.isVisible || window.level != NSNormalWindowLevel)
                        return;
                    id owner = window.windowController ?: window.delegate;
                    if (!owner || ![[NSBundle bundleForClass:[owner class]].bundlePath isEqualToString:sparkle.bundlePath])
                        return;
                    window.level = NSFloatingWindowLevel;
                    window.hidesOnDeactivate = YES;
                    [window orderFront:nil];
                }];
}

void *a1editSparkleStart(const QString &feed, bool automatic)
{
    @autoreleasepool {
        NSBundle *bundle = [NSBundle bundleWithPath:frameworkPath()];
        NSError *error = nil;
        if (!bundle || ![bundle loadAndReturnError:&error]) {
            NSLog(@"A1Edit: Sparkle didn't load: %@", error);
            return nullptr;
        }
        Class cls = NSClassFromString(@"SPUStandardUpdaterController");
        if (!cls)
            return nullptr;
        floatSparkleWindows(bundle);
        g_delegate = [A1SparkleDelegate new];
        g_delegate.feed = feed.toNSString();
        id<A1SparkleController> controller = [(id<A1SparkleController>)[cls alloc] initWithStartingUpdater:YES
                                                                                          updaterDelegate:g_delegate
                                                                                       userDriverDelegate:nil];
        if (!controller)
            return nullptr;
        id<A1SparkleUpdater> updater = [controller updater];
        updater.automaticallyChecksForUpdates = automatic ? YES : NO;
        return (void *)CFBridgingRetain(controller);
    }
}

void a1editSparkleCheck(void *controller)
{
    id<A1SparkleController> c = (__bridge id<A1SparkleController>)controller;
    [c checkForUpdates:nil];
}

void a1editSparkleSetAutomatic(void *controller, bool on)
{
    id<A1SparkleController> c = (__bridge id<A1SparkleController>)controller;
    id<A1SparkleUpdater> updater = [c updater];
    updater.automaticallyChecksForUpdates = on ? YES : NO;
}

void a1editSparkleRelease(void *controller)
{
    CFBridgingRelease(controller);
}
