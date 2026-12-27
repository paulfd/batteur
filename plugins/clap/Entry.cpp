#include "ClapPlugin.h"
#include <clap/entry.h>

namespace batteur::clap {
const void* pluginFactory(const char* id);

#ifndef BATTEUR_CLAP_UI
ClapPlugin* createPluginInstance(const clap_plugin_descriptor* desc, const clap_host* host)
{
    return new ClapPlugin(desc, host);
}
#endif
}

extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry = {
    CLAP_VERSION,
    [](const char*) -> bool { return true; },
    []() {},
    batteur::clap::pluginFactory
};
