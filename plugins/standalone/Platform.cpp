#include "Platform.h"
#include <iostream>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <X11/Xlib.h>
#endif

namespace batteur::standalone::platform {

#ifdef _WIN32

namespace {

    std::string toUtf8(const wchar_t* text)
    {
        if (!text || !*text)
            return {};

        const int len = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        if (len <= 1)
            return {};

        std::string out(static_cast<size_t>(len - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), len, nullptr, nullptr);
        return out;
    }

    std::wstring toWide(const std::string& text)
    {
        if (text.empty())
            return {};

        const int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
        if (len <= 1)
            return {};

        std::wstring out(static_cast<size_t>(len - 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), len);
        return out;
    }

} // namespace

std::vector<std::string> commandLine(int argc, char* argv[])
{
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (!wargv) {
        std::vector<std::string> args;
        args.reserve(static_cast<size_t>(argc));
        for (int i = 0; i < argc; ++i)
            args.emplace_back(argv[i]);

        return args;
    }

    std::vector<std::string> args;
    args.reserve(static_cast<size_t>(wargc));
    for (int i = 0; i < wargc; ++i)
        args.push_back(toUtf8(wargv[i]));

    LocalFree(wargv);
    return args;
}

void showError(const std::string& message)
{
    std::cerr << "batteur: " << message << '\n';
    const std::wstring wide = toWide(message);
    MessageBoxW(nullptr, wide.c_str(), L"batteur", MB_OK | MB_ICONERROR);
}

void setUpWindow(void* nativeWindow)
{
    const HWND window = static_cast<HWND>(nativeWindow);
    RECT before {};
    if (!window || !GetClientRect(window, &before))
        return;

    const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    SetWindowLongPtrW(window, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_THICKFRAME | WS_MAXIMIZEBOX));
    constexpr UINT kFlags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED;
    SetWindowPos(window, nullptr, 0, 0, 0, 0, kFlags | SWP_NOSIZE);

    // The borders are thinner now: keep the size of what is inside
    RECT after {};
    RECT outer {};
    if (GetClientRect(window, &after) && GetWindowRect(window, &outer)) {
        SetWindowPos(window, nullptr, 0, 0,
            (outer.right - outer.left) + (before.right - after.right),
            (outer.bottom - outer.top) + (before.bottom - after.bottom), kFlags);
    }
}

#else // Linux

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
}

void setUpWindow(void* nativeWindow)
{
    const auto window = reinterpret_cast<::Window>(nativeWindow);
    Display* display = window ? XOpenDisplay(nullptr) : nullptr;
    if (!display)
        return;

    // Rather than equal minimum and maximum sizes, which would have to follow the scale of the screen
    struct MotifHints {
        unsigned long flags;
        unsigned long functions;
        unsigned long decorations;
        long inputMode;
        unsigned long status;
    };
    constexpr unsigned long kHasFunctions = 1ul << 0;
    constexpr unsigned long kMove = 1ul << 2;
    constexpr unsigned long kMinimize = 1ul << 3;
    constexpr unsigned long kClose = 1ul << 5;
    const MotifHints hints { kHasFunctions, kMove | kMinimize | kClose, 0, 0, 0 };
    const Atom property = XInternAtom(display, "_MOTIF_WM_HINTS", False);
    XChangeProperty(display, window, property, property, 32, PropModeReplace,
        reinterpret_cast<const unsigned char*>(&hints), 5);
    XCloseDisplay(display);
}

#endif

} // namespace batteur::standalone::platform
