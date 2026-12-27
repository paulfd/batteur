#include "Platform.h"
#include <iostream>

#ifdef _WIN32
#include <shellapi.h>
#include <windows.h>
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

void setUpWindow(void*)
{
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

void setUpWindow(void*)
{
}

#endif

} // namespace batteur::standalone::platform
