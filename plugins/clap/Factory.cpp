#include "ClapPlugin.h"
#include "Ids.h"
#include "PresetDiscovery.h"
#include <clap/factory/plugin-factory.h>
#include <cstring>

namespace batteur::clap {
namespace {

    const char* const kFeatures[] = {
        CLAP_PLUGIN_FEATURE_NOTE_EFFECT,
        CLAP_PLUGIN_FEATURE_UTILITY,
        nullptr
    };

    const clap_plugin_descriptor kDescriptor = {
        CLAP_VERSION,
        kPluginId,
        kPluginName,
        kVendor,
        kUrl,
        kUrl,
        kSupportUrl,
        BATTEUR_PLUGIN_VERSION,
        kDescription,
        kFeatures
    };

    const clap_plugin_factory kPluginFactory = {
        [](const clap_plugin_factory*) -> uint32_t { return 1; },
        [](const clap_plugin_factory*, uint32_t index) -> const clap_plugin_descriptor* {
            return index == 0 ? &kDescriptor : nullptr;
        },
        [](const clap_plugin_factory*, const clap_host* host, const char* id) -> const clap_plugin* {
            if (!host || !id || std::strcmp(id, kPluginId) != 0)
                return nullptr;

            return createPluginInstance(&kDescriptor, host)->clapPlugin();
        }
    };

} // namespace

const void* pluginFactory(const char* id)
{
    if (!id)
        return nullptr;

    if (std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) == 0)
        return &kPluginFactory;

    if (std::strcmp(id, CLAP_PRESET_DISCOVERY_FACTORY_ID) == 0
        || std::strcmp(id, CLAP_PRESET_DISCOVERY_FACTORY_ID_COMPAT) == 0) {
        return &kPresetDiscoveryFactory;
    }

    return nullptr;
}

} // namespace batteur::clap
