#include "Desktop.h"
#include <utility>

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#elif !defined(__APPLE__)
#if defined(BATTEUR_HAS_PORTAL)
#include "Portal.h"
#endif
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
extern "C" {
extern char** environ;
}
#endif

namespace batteur::platform {

#if defined(_WIN32)

namespace {

    std::wstring utf8ToWide(const std::string& text)
    {
        if (text.empty())
            return {};

        const int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
        if (len <= 0)
            return {};

        std::wstring wide(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), wide.data(), len);
        return wide;
    }

    std::string wideToUtf8(const wchar_t* text)
    {
        if (!text || !*text)
            return {};

        const int len = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        if (len <= 1)
            return {};

        std::string utf8(static_cast<size_t>(len - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8.data(), len, nullptr, nullptr);
        return utf8;
    }

    std::string runDialog(const FileDialog::Request& request)
    {
        const bool save = request.kind == FileDialog::Kind::Save;
        IFileDialog* dialog = nullptr;
        if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr,
                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
            return {};

        dialog->SetTitle(utf8ToWide(request.title).c_str());
        DWORD options = 0;
        dialog->GetOptions(&options);
        options |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
        if (request.kind == FileDialog::Kind::Folder)
            options |= FOS_PICKFOLDERS;

        dialog->SetOptions(options);

        std::wstring pattern;
        for (const std::string& ext : request.extensions) {
            if (!pattern.empty())
                pattern += L';';

            pattern += L"*." + utf8ToWide(ext);
        }
        if (!pattern.empty()) {
            const COMDLG_FILTERSPEC filters[] = { { pattern.c_str(), pattern.c_str() }, { L"*.*", L"*.*" } };
            dialog->SetFileTypes(2, filters);
            if (!request.extensions.empty())
                dialog->SetDefaultExtension(utf8ToWide(request.extensions.front()).c_str());
        }

        IShellItem* folder = nullptr;
        std::wstring folderPath = utf8ToWide(request.folder);
        for (wchar_t& c : folderPath) {
            if (c == L'/')
                c = L'\\';
        }
        if (!folderPath.empty() && SUCCEEDED(SHCreateItemFromParsingName(folderPath.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
            dialog->SetFolder(folder);
            folder->Release();
        }

        std::string path;
        IShellItem* item = nullptr;
        HWND owner = request.window ? GetAncestor(static_cast<HWND>(request.window), GA_ROOT) : nullptr;
        if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&item))) {
            wchar_t* text = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text))) {
                path = wideToUtf8(text);
                CoTaskMemFree(text);
            }
            item->Release();
        }
        dialog->Release();
        return path;
    }

} // namespace

struct FileDialog::Impl {
    Request request;
    bool running = false;
};

FileDialog::FileDialog(const Request& request, std::function<void(const std::string&)> done)
    : impl_(new Impl { request, false })
    , done_(std::move(done))
{
}

FileDialog::~FileDialog() = default;

bool FileDialog::update()
{
    if (!impl_ || impl_->running)
        return impl_ != nullptr;

    impl_->running = true;
    const Request request = impl_->request;
    const std::weak_ptr<bool> alive = alive_;
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::string path = runDialog(request);
    if (SUCCEEDED(initialized))
        CoUninitialize();

    if (!alive.expired() && !path.empty())
        done_(path);

    return false;
}

void openUrl(const std::string& url)
{
    const std::wstring target = utf8ToWide(url);
    SHELLEXECUTEINFOW info {};
    info.cbSize = sizeof(info);
    info.lpVerb = L"open";
    info.lpFile = target.c_str();
    info.nShow = SW_SHOW;
    ShellExecuteExW(&info);
}

#elif !defined(__APPLE__)

namespace {

    pid_t runShell(const char* script, const std::vector<std::string>& arguments, int* output)
    {
        std::vector<char*> argv {
            const_cast<char*>("/bin/sh"),
            const_cast<char*>("-c"),
            const_cast<char*>(script),
            const_cast<char*>("batteur"),
        };
        for (const std::string& argument : arguments)
            argv.push_back(const_cast<char*>(argument.c_str()));

        argv.push_back(nullptr);

        std::vector<char*> environment;
        for (char** variable = environ; *variable; ++variable) {
            if (std::strncmp(*variable, "LD_LIBRARY_PATH=", 16) && std::strncmp(*variable, "LD_PRELOAD=", 11))
                environment.push_back(*variable);
        }
        environment.push_back(nullptr);

        int ends[2] = { -1, -1 };
        if (output && pipe2(ends, O_CLOEXEC) != 0)
            return -1;

        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        if (output)
            posix_spawn_file_actions_adddup2(&actions, ends[1], STDOUT_FILENO);

        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&attributes, 0);

        pid_t pid = -1;
        const int error = posix_spawn(&pid, argv[0], &actions, &attributes, argv.data(), environment.data());
        posix_spawn_file_actions_destroy(&actions);
        posix_spawnattr_destroy(&attributes);
        if (output) {
            close(ends[1]);
            if (error) {
                close(ends[0]);
            } else {
                fcntl(ends[0], F_SETFL, O_NONBLOCK);
                *output = ends[0];
            }
        }
        return error ? -1 : pid;
    }

    int waitFor(pid_t pid)
    {
        int status = -1;
        pid_t result;
        while ((result = waitpid(pid, &status, 0)) == -1 && errno == EINTR) {
        }
        return result == pid && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }

    constexpr int kNoDialog = 127;

    std::string buildPatternString(const std::vector<std::string>& extensions)
    {
        std::string pattern;
        for (const std::string& ext : extensions) {
            std::string upper = ext;
            for (char& c : upper) {
                if (c >= 'a' && c <= 'z')
                    c = static_cast<char>(c - 32);
            }
            if (!pattern.empty())
                pattern += ' ';

            pattern += "*." + ext;
            if (upper != ext)
                pattern += " *." + upper;
        }
        return pattern;
    }

} // namespace

struct FileDialog::Impl {
    Request request;
#if defined(BATTEUR_HAS_PORTAL)
    std::unique_ptr<PortalDialog> portal;
#endif
    pid_t pid = -1;
    int output = -1;
    std::string text;

    ~Impl()
    {
        if (output >= 0)
            close(output);

        if (pid > 0) {
            kill(-pid, SIGKILL);
            waitFor(pid);
        }
    }

    void runScript();
};

FileDialog::FileDialog(const Request& request, std::function<void(const std::string&)> done)
    : impl_(std::make_unique<Impl>())
    , done_(std::move(done))
{
    impl_->request = request;
#if defined(BATTEUR_HAS_PORTAL)
    impl_->portal = std::make_unique<PortalDialog>(request);
#else
    impl_->runScript();
#endif
}

void FileDialog::Impl::runScript()
{
    static constexpr const char* script = R"sh(
kind=$1 title=$2 folder=$3 pattern=$4
[ -n "$pattern" ] || pattern="*"
if command -v zenity >/dev/null 2>&1; then
    set -- --file-selection --title="$title"
    [ -n "$folder" ] && set -- "$@" --filename="$folder/"
    case $kind in
        folder) set -- "$@" --directory ;;
        save) set -- "$@" --save --confirm-overwrite ;;
    esac
    [ "$kind" != folder ] && set -- "$@" --file-filter="$pattern | $pattern" --file-filter="* | *"
    exec zenity "$@" 2>/dev/null
elif command -v kdialog >/dev/null 2>&1; then
    [ -n "$folder" ] || folder=$HOME
    filter="$pattern ($pattern)|* (*)"
    case $kind in
        folder) exec kdialog --title "$title" --getexistingdirectory "$folder" ;;
        save) exec kdialog --title "$title" --getsavefilename "$folder" "$filter" ;;
        *) exec kdialog --title "$title" --getopenfilename "$folder" "$filter" ;;
    esac
fi
exit 127
)sh";
    const char* kind = request.kind == Kind::Folder ? "folder" : request.kind == Kind::Save ? "save" : "open";
    pid = runShell(script, { kind, request.title, request.folder, buildPatternString(request.extensions) }, &output);
}

FileDialog::~FileDialog() = default;

bool FileDialog::update()
{
    if (!impl_)
        return false;

#if defined(BATTEUR_HAS_PORTAL)
    if (impl_->portal) {
        const PortalDialog::State state = impl_->portal->update();
        if (state == PortalDialog::State::Open)
            return true;

        if (state == PortalDialog::State::Closed) {
            const std::string path = impl_->portal->path();
            impl_.reset();
            if (!path.empty())
                done_(path);

            return false;
        }
        impl_->portal.reset();
        impl_->runScript();
    }
#endif
    if (impl_->pid <= 0) {
        unavailable_ = true;
        return false;
    }

    char buffer[1024];
    ssize_t count;
    while ((count = read(impl_->output, buffer, sizeof(buffer))) > 0)
        impl_->text.append(buffer, static_cast<size_t>(count));

    if (count < 0 && (errno == EAGAIN || errno == EINTR))
        return true;

    const int code = waitFor(impl_->pid);
    unavailable_ = code == kNoDialog;
    impl_->pid = -1;
    std::string path = code <= 0 ? std::move(impl_->text) : "";
    impl_.reset();
    while (!path.empty() && path.back() == '\n')
        path.pop_back();

    if (!path.empty())
        done_(path);

    return false;
}

void openUrl(const std::string& url)
{
    const pid_t pid = runShell("xdg-open \"$1\" >/dev/null 2>&1 &", { url }, nullptr);
    if (pid > 0)
        waitFor(pid);
}

#endif

} // namespace batteur::platform
