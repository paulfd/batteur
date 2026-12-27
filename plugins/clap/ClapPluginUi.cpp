#include "ClapPlugin.h"
#include "../ui/Editor.h"
#include <clap/helpers/host-proxy.hh>
#include <clap/helpers/host-proxy.hxx>
#include <clap/helpers/plugin.hxx>
#include <cstring>
#include <memory>

namespace batteur::clap {

namespace {
#if defined(_WIN32)
    constexpr const char* kWindowApi = CLAP_WINDOW_API_WIN32;
#elif defined(__APPLE__)
    constexpr const char* kWindowApi = CLAP_WINDOW_API_COCOA;
#else
    constexpr const char* kWindowApi = CLAP_WINDOW_API_X11;
#endif
} // namespace

class ClapPluginGui final : public ClapPlugin {
public:
    using ClapPlugin::ClapPlugin;

    bool implementsGui() const noexcept override { return true; }

    bool guiIsApiSupported(const char* api, bool isFloating) noexcept override
    {
        return !isFloating && api && !std::strcmp(api, kWindowApi) && ui::Editor::supported();
    }

    bool guiGetPreferredApi(const char** api, bool* isFloating) noexcept override
    {
        *api = kWindowApi;
        *isFloating = false;
        return ui::Editor::supported();
    }

    bool guiCreate(const char* api, bool isFloating) noexcept override
    {
        if (!guiIsApiSupported(api, isFloating))
            return false;

        try {
            editor_ = std::make_unique<ui::Editor>(static_cast<plugin::EditorHost&>(*this), editorState_);
            editor_->onResizeRequest = [this] {
                return !_host.canUseGui() || _host.guiRequestResize(editor_->width(), editor_->height());
            };
            return true;
        } catch (...) {
            return false;
        }
    }

    void guiDestroy() noexcept override
    {
#ifdef __linux__
        if (editorFd_ >= 0 && _host.canUsePosixFdSupport())
            _host.posixFdSupportUnregister(editorFd_);

        if (editorTimer_ != CLAP_INVALID_ID && _host.canUseTimerSupport())
            _host.timerSupportUnregister(editorTimer_);

        editorFd_ = -1;
        editorTimer_ = CLAP_INVALID_ID;
#endif
        editor_.reset();
    }

    bool guiSetParent(const clap_window* window) noexcept override
    {
        if (!editor_ || !window || !editor_->attach(window->ptr))
            return false;

#ifdef __linux__
        const int fd = editor_->fileDescriptor();
        if (fd >= 0 && _host.canUsePosixFdSupport()
            && _host.posixFdSupportRegister(fd, CLAP_POSIX_FD_READ | CLAP_POSIX_FD_ERROR)) {
            editorFd_ = fd;
        } else if (!_host.canUseTimerSupport() || !_host.timerSupportRegister(16, &editorTimer_)) {
            return false;
        }
#endif
        return true;
    }

    bool guiShow() noexcept override
    {
        if (!editor_)
            return false;

        editor_->show();
        return true;
    }

    bool guiHide() noexcept override
    {
        if (!editor_)
            return false;

        editor_->hide();
        return true;
    }

    bool guiCanResize() const noexcept override { return true; }

    bool guiGetResizeHints(clap_gui_resize_hints_t* hints) noexcept override
    {
        if (!hints)
            return false;

        *hints = {};
        hints->can_resize_horizontally = true;
        hints->can_resize_vertically = true;
        return true;
    }

    bool guiAdjustSize(uint32_t* width, uint32_t* height) noexcept override
    {
        if (!editor_ || !width || !height)
            return false;

        editor_->adjustSize(*width, *height);
        return true;
    }

    bool guiSetSize(uint32_t width, uint32_t height) noexcept override
    {
        if (!editor_)
            return false;

        editor_->setSize(width, height);
        return true;
    }

    bool guiGetSize(uint32_t* width, uint32_t* height) noexcept override
    {
        if (!editor_ || !width || !height)
            return false;

        *width = editor_->width();
        *height = editor_->height();
        return true;
    }

#ifdef __linux__
    bool implementsPosixFdSupport() const noexcept override { return true; }
    void onPosixFd(int, clap_posix_fd_flags_t) noexcept override
    {
        if (editor_)
            editor_->processEvents();
    }

    bool implementsTimerSupport() const noexcept override { return true; }
    void onTimer(clap_id) noexcept override
    {
        if (editor_)
            editor_->processEvents();
    }
#endif

private:
    ui::EditorState editorState_;
    std::unique_ptr<ui::Editor> editor_;
#ifdef __linux__
    int editorFd_ = -1;
    clap_id editorTimer_ = CLAP_INVALID_ID;
#endif
};

ClapPlugin* createPluginInstance(const clap_plugin_descriptor* desc, const clap_host* host)
{
    return new ClapPluginGui(desc, host);
}

} // namespace batteur::clap
