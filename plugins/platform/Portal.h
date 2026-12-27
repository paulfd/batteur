#pragma once

#include "Desktop.h"

namespace batteur::platform {

/**
 * @brief File dialog of xdg-desktop-portal for Linux.
 *
 * Loads libdbus-1 dynamically at runtime so plugins do not link against D-Bus.
 */
class PortalDialog {
public:
    explicit PortalDialog(const FileDialog::Request& request);
    ~PortalDialog();

    enum class State {
        Open,
        Closed,
        Unavailable,
    };

    State update();
    const std::string& path() const noexcept { return path_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string path_;
};

} // namespace batteur::platform
