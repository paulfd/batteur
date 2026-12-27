#include "Desktop.h"
#import <AppKit/AppKit.h>

namespace batteur::platform {

namespace {

    NSString* toNS(const std::string& text)
    {
        NSString* converted = [NSString stringWithUTF8String:text.c_str()];
        return converted ? converted : @"";
    }

} // namespace

struct FileDialog::Impl {
    NSSavePanel* panel = nil;
    bool closed = false;
    std::string path;
};

FileDialog::FileDialog(const Request& request, std::function<void(const std::string&)> done)
    : impl_(new Impl)
    , done_(std::move(done))
{
    if (request.kind == Kind::Save) {
        impl_->panel = [NSSavePanel savePanel];
    } else {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = request.kind == Kind::Open;
        panel.canChooseDirectories = request.kind == Kind::Folder;
        panel.canCreateDirectories = YES;
        impl_->panel = panel;
    }
    impl_->panel.message = toNS(request.title);
    if (!request.folder.empty())
        impl_->panel.directoryURL = [NSURL fileURLWithPath:toNS(request.folder) isDirectory:YES];

    if (!request.extensions.empty()) {
        NSMutableArray<NSString*>* types = [NSMutableArray array];
        for (const std::string& ext : request.extensions)
            [types addObject:toNS(ext)];

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        impl_->panel.allowedFileTypes = types;
#pragma clang diagnostic pop
    }

    NSWindow* window = ((__bridge NSView*)request.window).window;
    if (window && window.level > NSNormalWindowLevel)
        impl_->panel.level = window.level + 1;

    Impl* impl = impl_.get();
    const std::weak_ptr<bool> alive = alive_;
    NSSavePanel* panel = impl_->panel;
    [panel beginWithCompletionHandler:^(NSModalResponse response) {
        if (alive.expired())
            return;

        if (response == NSModalResponseOK && panel.URL)
            impl->path = panel.URL.fileSystemRepresentation;

        impl->closed = true;
    }];
}

FileDialog::~FileDialog()
{
    alive_.reset();
    if (impl_ && !impl_->closed)
        [impl_->panel cancel:nil];
}

bool FileDialog::update()
{
    if (!impl_ || !impl_->closed)
        return impl_ != nullptr;

    const std::string path = impl_->path;
    impl_.reset();
    if (!path.empty())
        done_(path);

    return false;
}

void openUrl(const std::string& url)
{
    [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:toNS(url)]];
}

} // namespace batteur::platform
