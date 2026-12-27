#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace batteur::platform {

/**
 * @brief Native non-blocking file dialog (except on Windows where it runs modally).
 */
class FileDialog {
public:
    enum class Kind {
        Open,
        Save,
        Folder,
    };

    struct Request {
        Kind kind = Kind::Open;
        std::string title;
        std::string folder;
        std::vector<std::string> extensions; // e.g. { "json", "sty", "prs" }
        void* window = nullptr; // native parent window handle
    };

    FileDialog(const Request& request, std::function<void(const std::string&)> done);
    ~FileDialog();

    /// Poll periodically on the UI thread. Returns false when closed.
    bool update();
    bool unavailable() const noexcept { return unavailable_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::function<void(const std::string&)> done_;
    bool unavailable_ = false;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

void openUrl(const std::string& url);

} // namespace batteur::platform
