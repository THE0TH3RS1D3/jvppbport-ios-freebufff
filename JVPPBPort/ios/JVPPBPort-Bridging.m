// JVPPBPort: the iOS app's side of the port that needs UIKit, called from the
// C code (jvppbport.h):
//   PortIosPickRom()           opens iOS's file picker for the player's ROM
//                              (setup.c). The chosen file is copied into the
//                              app's temporary folder and handed to the setup
//                              screen as a dropped file (SDL_EVENT_DROP_FILE),
//                              as Android does; PortIosPickedFileDone() deletes
//                              the copy once it has been read.
//   PortIosVibrate(on)         the game's rumble motor on the phone: pulses
//                              the Taptic Engine while on (pad.c).
//
// The SDL window, input and life cycle live in SDL3's UIKit backend and
// platform.c; the game itself is the same C code as the other systems.

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <dispatch/dispatch.h>

#include <stdio.h>
#include <string.h>

#include "jvppbport.h"

#define PICKED_NAME "/jvppbport-rom.gba"

@interface JVPPBPortRomPicker : NSObject <UIDocumentPickerDelegate>
@end

static JVPPBPortRomPicker *sRomPicker;

@implementation JVPPBPortRomPicker

// The player chose a file: copy it into our temporary folder and hand the
// copy to the game as if it had been dropped on the window.
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls
{
    __strong JVPPBPortRomPicker *keepAlive = sRomPicker;
    NSURL *url = urls.firstObject;
    NSString *destination = [NSTemporaryDirectory() stringByAppendingPathComponent:@"jvppbport-rom.gba"];

    (void)controller;
    (void)keepAlive;
    sRomPicker = nil;
    if (!url)
        return;

    BOOL scoped = [url startAccessingSecurityScopedResource];
    NSFileManager *files = [NSFileManager defaultManager];
    [files removeItemAtPath:destination error:nil];
    NSError *error = nil;
    BOOL copied = [files copyItemAtURL:url toURL:[NSURL fileURLWithPath:destination] error:&error];
    if (scoped)
        [url stopAccessingSecurityScopedResource];

    if (!copied)
    {
        fprintf(stderr, "JVPPBPort: couldn't copy the chosen file: %s\n",
                error ? error.localizedDescription.UTF8String : "unknown error");
        return;
    }
    // platform.c copies the path and queues the drop events; the copy is
    // deleted by PortIosPickedFileDone once the setup screen has read it.
    PortIosPostDropFile(destination.fileSystemRepresentation);
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller
{
    __strong JVPPBPortRomPicker *keepAlive = sRomPicker;

    (void)controller;
    (void)keepAlive;
    sRomPicker = nil;
}

@end

static UIWindow *KeyWindow(void)
{
    UIWindow *first = nil;

    for (UIScene *scene in UIApplication.sharedApplication.connectedScenes)
    {
        UIWindowScene *windowScene;

        if (![scene isKindOfClass:[UIWindowScene class]])
            continue;
        windowScene = (UIWindowScene *)scene;
        for (UIWindow *window in windowScene.windows)
        {
            if (!first)
                first = window;
            if (window.isKeyWindow)
                return window;
        }
    }
    return first;
}

// Opens iOS's file picker (UTTypeData: any file; the ROM is checked by its
// SHA-1 once chosen). Called on the main thread from the setup screen.
void PortIosPickRom(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        UIWindow *window = KeyWindow();
        UIViewController *root = window.rootViewController;
        UIDocumentPickerViewController *picker;

        if (sRomPicker || !root)
            return;
        while (root.presentedViewController)
            root = root.presentedViewController;
        sRomPicker = [[JVPPBPortRomPicker alloc] init];
        picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeData ] asCopy:YES];
        picker.delegate = sRomPicker;
        picker.allowsMultipleSelection = NO;
        [root presentViewController:picker animated:YES completion:nil];
    });
}

// Deletes the copy the picker made once the setup screen has read it.
void PortIosPickedFileDone(const char *path)
{
    size_t len;

    if (!path)
        return;
    len = strlen(path);
    if (len > strlen(PICKED_NAME) && strcmp(path + len - strlen(PICKED_NAME), PICKED_NAME) == 0)
        remove(path);
}

// ---- Rumble: the phone's Taptic Engine ----
// A rumble lasts as long as the game keeps it on (pad.c calls on again now
// and then). While on, a medium impact every 0.12 s makes a continuous
// rumble; off stops it. On the Simulator these calls do nothing.

static UIImpactFeedbackGenerator *sHaptic;
static NSTimer *sHapticTimer;

void PortIosVibrate(int on)
{
    if (on)
    {
        UIImpactFeedbackGenerator *generator;
        __weak UIImpactFeedbackGenerator *weakGenerator;

        if (sHapticTimer)
            return;  // already rumbling
        generator = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleMedium];
        sHaptic = generator;
        [generator prepare];
        [generator impactOccurred];
        weakGenerator = generator;
        sHapticTimer = [NSTimer scheduledTimerWithTimeInterval:0.12 repeats:YES block:^(NSTimer *timer) {
            UIImpactFeedbackGenerator *strongGenerator = weakGenerator;

            if (strongGenerator)
                [strongGenerator impactOccurred];
            else
                [timer invalidate];
        }];
    }
    else
    {
        [sHapticTimer invalidate];
        sHapticTimer = nil;
        sHaptic = nil;
    }
}
