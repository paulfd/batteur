#include <clap/entry.h>

namespace batteur::clap {
const void* pluginFactory(const char* id);
}

extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry = {
    CLAP_VERSION,
    [](const char*) -> bool { return true; },
    []() {},
    batteur::clap::pluginFactory
};
