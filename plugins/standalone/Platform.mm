#include "Platform.h"
#import <AppKit/AppKit.h>
#include <iostream>

namespace batteur::standalone::platform {

std::vector<std::string> commandLine(int argc, char* argv[])
{
    std::vector<std::string> args;
    args.reserve(static_cast<size_t>(argc));
    for (int i = 0; i < argc; ++i)
        args.emplace_back(argv[i]);

    return args;
}

void showError(const std::string& message)
{
    std::cerr << "batteur: " << message << '\n';
    @autoreleasepool {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.alertStyle = NSAlertStyleCritical;
        alert.messageText = @"batteur";
        alert.informativeText = [NSString stringWithUTF8String:message.c_str()] ?: @"Unexpected error";
        [alert runModal];
    }
}

void setUpWindow(void* nativeWindow)
{
    if (!nativeWindow)
        return;

    @autoreleasepool {
        id obj = (__bridge id)nativeWindow;
        NSWindow* window = [obj isKindOfClass:[NSWindow class]] ? (NSWindow*)obj : [(NSView*)obj window];
        if (!window)
            return;

        window.styleMask &= ~NSWindowStyleMaskResizable;
        window.collectionBehavior |= NSWindowCollectionBehaviorFullScreenNone;
        window.titlebarAppearsTransparent = YES;
        window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    }
}

} // namespace batteur::standalone::platform
