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
//   PortIosHttpRequest(...)    an https request for RetroAchievements
//                              (http.c), through NSURLSession. No redirects
//                              are followed; the system checks the server's
//                              certificate.
//
// The SDL window, input and life cycle live in SDL3's UIKit backend and
// platform.c; the game itself is the same C code as the other systems.

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <dispatch/dispatch.h>

#include <stdio.h>
#include <stdlib.h>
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

// ---- RetroAchievements HTTP ----
// Only http.c calls this, after checking that the address is https:// and
// retroachievements.org. Redirects are refused (the request goes no further);
// NSURLSession checks the server's certificate itself.

@interface JVPPBPortHttpDelegate : NSObject <NSURLSessionDelegate, NSURLSessionTaskDelegate>
@end

@implementation JVPPBPortHttpDelegate

- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))completionHandler
{
    (void)session;
    (void)task;
    (void)response;
    (void)request;
    completionHandler(nil);
}

@end

int PortIosHttpRequest(const char *url, const char *post, const char *type, const char *agent, int timeoutMs,
                       int *status, char **body, size_t *length)
{
    NSString *urlString;
    NSURL *u;
    NSMutableURLRequest *request;
    BOOL hasBody;
    NSURLSessionConfiguration *config;
    JVPPBPortHttpDelegate *delegate;
    NSURLSession *session;
    dispatch_semaphore_t done;
    __block NSData *reply;
    __block NSInteger code;
    NSURLSessionDataTask *task;
    long waited;
    size_t n;
    char *copy = NULL;

    if (!url || !status || !body || !length)
        return 0;
    *status = 0;
    *body = NULL;
    *length = 0;
    urlString = [NSString stringWithUTF8String:url];
    u = urlString ? [NSURL URLWithString:urlString] : nil;
    if (!u || ![[u scheme] isEqualToString:@"https"])
        return 0;
    request = [NSMutableURLRequest requestWithURL:u
        cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:(NSTimeInterval)timeoutMs / 1000.0];
    hasBody = post && post[0];
    request.HTTPMethod = hasBody ? @"POST" : @"GET";
    if (agent)
        [request setValue:[NSString stringWithUTF8String:agent] forHTTPHeaderField:@"User-Agent"];
    if (hasBody)
    {
        request.HTTPBody = [NSData dataWithBytes:post length:strlen(post)];
        [request setValue:[NSString stringWithUTF8String:(type ? type : "application/x-www-form-urlencoded")]
       forHTTPHeaderField:@"Content-Type"];
    }
    config = [NSURLSessionConfiguration ephemeralSessionConfiguration];
    config.timeoutIntervalForRequest = (NSTimeInterval)timeoutMs / 1000.0;
    config.timeoutIntervalForResource = (NSTimeInterval)timeoutMs / 1000.0;
    config.HTTPShouldSetCookies = NO;
    config.HTTPCookieAcceptPolicy = NSHTTPCookieAcceptPolicyNever;
    delegate = [[JVPPBPortHttpDelegate alloc] init];
    session = [NSURLSession sessionWithConfiguration:config delegate:delegate delegateQueue:nil];
    done = dispatch_semaphore_create(0);
    reply = nil;
    code = 0;
    task = [session dataTaskWithRequest:request
        completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
            (void)error;
            if ([response isKindOfClass:[NSHTTPURLResponse class]])
                code = ((NSHTTPURLResponse *)response).statusCode;
            if (code != 0 && data)
                reply = data;
            dispatch_semaphore_signal(done);
        }];
    [task resume];
    waited = dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(timeoutMs + 1000) * NSEC_PER_MSEC));
    if (waited != 0)
    {
        [task cancel];
        [session invalidateAndCancel];
        return 0;
    }
    (void)delegate;
    [session finishTasksAndInvalidate];
    if (code == 0)
        return 0;
    n = reply ? reply.length : 0;
    if (n > 0)
    {
        copy = malloc(n);
        if (!copy)
            return 0;
        memcpy(copy, reply.bytes, n);
    }
    *status = (int)code;
    *body = copy;
    *length = n;
    return 1;
}
