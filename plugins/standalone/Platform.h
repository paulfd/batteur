#pragma once

#include <string>
#include <vector>

namespace batteur::standalone::platform {

/// Command line arguments as UTF-8 strings (uses GetCommandLineW on Windows).
std::vector<std::string> commandLine(int argc, char* argv[]);

/// Shows a fatal or startup error to the user.
void showError(const std::string& message);

/// Platform-specific native window setup, which also keeps the user from resizing the window.
void setUpWindow(void* nativeWindow);

} // namespace batteur::standalone::platform
