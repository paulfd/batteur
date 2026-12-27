#include "Lv2Plugin.h"
#include <cstdlib>
#include <cstring>
#include <lv2/core/lv2_util.h>

namespace {

using batteur::lv2::Lv2Plugin;

char* duplicateString(const std::string& str)
{
    char* copy = static_cast<char*>(std::malloc(str.size() + 1));
    if (copy)
        std::memcpy(copy, str.c_str(), str.size() + 1);

    return copy;
}

LV2_Handle instantiate(
    const LV2_Descriptor* descriptor,
    double rate,
    const char* bundlePath,
    const LV2_Feature* const* features)
{
    (void)descriptor;

    Lv2Plugin::Features f;
    f.map = static_cast<LV2_URID_Map*>(lv2_features_data(features, LV2_URID__map));
    f.unmap = static_cast<LV2_URID_Unmap*>(lv2_features_data(features, LV2_URID__unmap));
    f.worker = static_cast<LV2_Worker_Schedule*>(lv2_features_data(features, LV2_WORKER__schedule));
    f.log = static_cast<LV2_Log_Log*>(lv2_features_data(features, LV2_LOG__log));
    f.midnam = static_cast<LV2_Midnam*>(lv2_features_data(features, LV2_MIDNAM__update));
    f.inlineDisplay = static_cast<LV2_Inline_Display*>(lv2_features_data(features, LV2_INLINEDISPLAY__queue_draw));
    f.hmi = static_cast<MOD_HMI_WidgetControl*>(lv2_features_data(features, MOD_HMI__WidgetControl));
    f.options = static_cast<const LV2_Options_Option*>(lv2_features_data(features, LV2_OPTIONS__options));

    if (!f.map || !f.worker)
        return nullptr;

    try {
        return new Lv2Plugin(rate, bundlePath, f);
    } catch (...) {
        return nullptr;
    }
}

void cleanup(LV2_Handle instance)
{
    delete static_cast<Lv2Plugin*>(instance);
}

void connectPort(LV2_Handle instance, uint32_t port, void* data)
{
    static_cast<Lv2Plugin*>(instance)->connectPort(port, data);
}

void activate(LV2_Handle instance)
{
    static_cast<Lv2Plugin*>(instance)->activate();
}

void deactivate(LV2_Handle instance)
{
    static_cast<Lv2Plugin*>(instance)->deactivate();
}

void run(LV2_Handle instance, uint32_t sampleCount)
{
    static_cast<Lv2Plugin*>(instance)->run(sampleCount);
}

uint32_t getOptions(LV2_Handle instance, LV2_Options_Option* options)
{
    return static_cast<Lv2Plugin*>(instance)->getOptions(options);
}

uint32_t setOptions(LV2_Handle instance, const LV2_Options_Option* options)
{
    return static_cast<Lv2Plugin*>(instance)->setOptions(options);
}

LV2_State_Status saveState(
    LV2_Handle instance,
    LV2_State_Store_Function store,
    LV2_State_Handle handle,
    uint32_t flags,
    const LV2_Feature* const* features)
{
    (void)flags;
    return static_cast<Lv2Plugin*>(instance)->save(store, handle, features);
}

LV2_State_Status restoreState(
    LV2_Handle instance,
    LV2_State_Retrieve_Function retrieve,
    LV2_State_Handle handle,
    uint32_t flags,
    const LV2_Feature* const* features)
{
    (void)flags;
    return static_cast<Lv2Plugin*>(instance)->restore(retrieve, handle, features);
}

LV2_Worker_Status work(
    LV2_Handle instance,
    LV2_Worker_Respond_Function respond,
    LV2_Worker_Respond_Handle handle,
    uint32_t size,
    const void* data)
{
    (void)respond;
    (void)handle;
    return static_cast<Lv2Plugin*>(instance)->work(size, data);
}

LV2_Worker_Status workResponse(LV2_Handle instance, uint32_t size, const void* data)
{
    return static_cast<Lv2Plugin*>(instance)->workResponse(size, data);
}

char* midnamXml(LV2_Handle instance)
{
    return duplicateString(static_cast<Lv2Plugin*>(instance)->midnam());
}

char* midnamModel(LV2_Handle instance)
{
    return duplicateString(static_cast<Lv2Plugin*>(instance)->midnamModel());
}

void midnamFree(char* str)
{
    std::free(str);
}

LV2_Inline_Display_Image_Surface* renderDisplay(LV2_Handle instance, uint32_t w, uint32_t h)
{
    return static_cast<Lv2Plugin*>(instance)->renderDisplay(w, h);
}

void hmiAddressed(LV2_Handle instance, uint32_t index, MOD_HMI_Addressing addressing, const MOD_HMI_AddressingInfo* info)
{
    static_cast<Lv2Plugin*>(instance)->hmiAddressed(index, addressing, info);
}

void hmiUnaddressed(LV2_Handle instance, uint32_t index)
{
    static_cast<Lv2Plugin*>(instance)->hmiUnaddressed(index);
}

const void* extensionData(const char* uri)
{
    static const LV2_Options_Interface kOptions = { getOptions, setOptions };
    static const LV2_State_Interface kState = { saveState, restoreState };
    static const LV2_Worker_Interface kWorker = { work, workResponse, nullptr };
    static const LV2_Midnam_Interface kMidnam = { midnamXml, midnamModel, midnamFree };
    static const LV2_Inline_Display_Interface kInlineDisplay = { renderDisplay };
    static const MOD_HMI_PluginNotification kModHmi = { hmiAddressed, hmiUnaddressed };

    if (!std::strcmp(uri, LV2_OPTIONS__interface))
        return &kOptions;

    if (!std::strcmp(uri, LV2_STATE__interface))
        return &kState;

    if (!std::strcmp(uri, LV2_WORKER__interface))
        return &kWorker;

    if (!std::strcmp(uri, LV2_MIDNAM__interface))
        return &kMidnam;

    if (!std::strcmp(uri, LV2_INLINEDISPLAY__interface))
        return &kInlineDisplay;

    if (!std::strcmp(uri, MOD_HMI__PluginNotification))
        return &kModHmi;

    return nullptr;
}

const LV2_Descriptor kDescriptor = {
    batteur::lv2::kPluginUri,
    instantiate,
    connectPort,
    activate,
    run,
    deactivate,
    cleanup,
    extensionData
};

} // namespace

LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(uint32_t index)
{
    return index == 0 ? &kDescriptor : nullptr;
}
