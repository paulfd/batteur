#include "PresetDiscovery.h"
#include "BundledBeats.h"
#include "Ids.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>

namespace batteur::clap {

namespace fs = std::filesystem;

namespace {

    const clap_preset_discovery_provider_descriptor kProviderDescriptor = {
        CLAP_VERSION,
        kPresetProviderId,
        kPresetProviderName,
        kVendor
    };

    struct Provider {
        clap_preset_discovery_provider clap {};
        const clap_preset_discovery_indexer* indexer = nullptr;
    };

    Provider& providerSelf(const clap_preset_discovery_provider* p)
    {
        return *static_cast<Provider*>(p->provider_data);
    }

    std::string soundpackIdForGroup(const std::string& group)
    {
        std::string id = "factory.";
        for (char ch : group) {
            if (std::isalnum(static_cast<unsigned char>(ch)))
                id += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            else if (!id.empty() && id.back() != '.')
                id += '_';
        }
        return id;
    }

    fs::path userBeatsDirectory()
    {
#if defined(_WIN32)
        if (const char* appdata = std::getenv("APPDATA"))
            return fs::path(appdata) / "batteur" / "beats";
#elif defined(__APPLE__)
        if (const char* home = std::getenv("HOME"))
            return fs::path(home) / "Library" / "Application Support" / "batteur" / "beats";
#else
        if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg)
            return fs::path(xdg) / "batteur" / "beats";

        if (const char* home = std::getenv("HOME"); home && *home)
            return fs::path(home) / ".local" / "share" / "batteur" / "beats";
#endif
        return {};
    }

    bool init(const clap_preset_discovery_provider* clapProvider)
    {
        const auto* indexer = providerSelf(clapProvider).indexer;
        if (!indexer)
            return false;

        const clap_preset_discovery_filetype jsonType = { "Batteur Beat", "JSON beat description", "json" };
        const clap_preset_discovery_filetype styType = { "Yamaha Style", "Yamaha SFF style file", "sty" };
        const clap_preset_discovery_filetype prsType = { "Yamaha Pro Style", "Yamaha PRS style file", "prs" };
        indexer->declare_filetype(indexer, &jsonType);
        indexer->declare_filetype(indexer, &styType);
        indexer->declare_filetype(indexer, &prsType);

        // Declare factory soundpacks grouped by beat group.
        std::set<std::string> seenGroups;
        for (const auto& beat : plugin::bundledBeats()) {
            const std::string group = (beat.group && *beat.group) ? beat.group : "Other";
            if (!seenGroups.insert(group).second)
                continue;

            const std::string spId = soundpackIdForGroup(group);
            const clap_preset_discovery_soundpack sp = {
                CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT,
                spId.c_str(),
                group.c_str(),
                nullptr,
                kVendor,
                nullptr,
                nullptr,
                CLAP_TIMESTAMP_UNKNOWN
            };
            indexer->declare_soundpack(indexer, &sp);
        }

        // Factory location inside the plugin binary.
        const clap_preset_discovery_location factoryLocation = {
            CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT,
            "Factory Beats",
            CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN,
            nullptr
        };
        indexer->declare_location(indexer, &factoryLocation);

        // Optional user beat directory.
        try {
            const fs::path userDir = userBeatsDirectory();
            std::error_code ec;
            if (!userDir.empty() && fs::is_directory(userDir, ec)) {
                const std::string dirStr = userDir.u8string();
                const clap_preset_discovery_location userLocation = {
                    CLAP_PRESET_DISCOVERY_IS_USER_CONTENT,
                    "User Beats",
                    CLAP_PRESET_DISCOVERY_LOCATION_FILE,
                    dirStr.c_str()
                };
                indexer->declare_location(indexer, &userLocation);
            }
        } catch (...) {
        }

        return true;
    }

    void emitBundledMetadata(const plugin::BundledBeat& beat, const clap_preset_discovery_metadata_receiver* receiver)
    {
        if (!receiver->begin_preset(receiver, beat.name, beat.id))
            return;

        const clap_universal_plugin_id pluginId = { "clap", kPluginId };
        receiver->add_plugin_id(receiver, &pluginId);

        const std::string group = (beat.group && *beat.group) ? beat.group : "Other";
        const std::string spId = soundpackIdForGroup(group);
        receiver->set_soundpack_id(receiver, spId.c_str());

        if (beat.author && *beat.author)
            receiver->add_creator(receiver, beat.author);

        receiver->add_feature(receiver, group.c_str());
        if (beat.family && *beat.family)
            receiver->add_feature(receiver, beat.family);

        const std::string desc = std::to_string(static_cast<int>(beat.bpm)) + " BPM, "
            + std::to_string(beat.timeNum) + "/" + std::to_string(beat.timeDenom);
        receiver->set_description(receiver, desc.c_str());
    }

    bool getMetadata(
        const clap_preset_discovery_provider* clapProvider,
        uint32_t locationKind,
        const char* location,
        const clap_preset_discovery_metadata_receiver* receiver)
    {
        (void)clapProvider;
        if (!receiver || !receiver->begin_preset)
            return false;

        if (locationKind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN) {
            for (const auto& beat : plugin::bundledBeats())
                emitBundledMetadata(beat, receiver);

            return true;
        }

        if (locationKind == CLAP_PRESET_DISCOVERY_LOCATION_FILE && location && *location) {
            const fs::path path = fs::u8path(location);
            const std::string name = path.stem().u8string();
            if (!receiver->begin_preset(receiver, name.c_str(), nullptr))
                return false;

            const clap_universal_plugin_id pluginId = { "clap", kPluginId };
            receiver->add_plugin_id(receiver, &pluginId);
            return true;
        }

        return false;
    }

} // namespace

const clap_preset_discovery_factory kPresetDiscoveryFactory = {
    [](const clap_preset_discovery_factory*) -> uint32_t { return 1; },
    [](const clap_preset_discovery_factory*, uint32_t index) -> const clap_preset_discovery_provider_descriptor* {
        return index == 0 ? &kProviderDescriptor : nullptr;
    },
    [](const clap_preset_discovery_factory*, const clap_preset_discovery_indexer* indexer, const char* id)
        -> const clap_preset_discovery_provider* {
        if (!id || std::strcmp(id, kProviderDescriptor.id) != 0)
            return nullptr;

        auto* provider = new Provider();
        provider->indexer = indexer;
        provider->clap = {
            &kProviderDescriptor,
            provider,
            init,
            [](const clap_preset_discovery_provider* p) { delete &providerSelf(p); },
            getMetadata,
            [](const clap_preset_discovery_provider*, const char*) -> const void* { return nullptr; }
        };
        return &provider->clap;
    }
};

} // namespace batteur::clap
