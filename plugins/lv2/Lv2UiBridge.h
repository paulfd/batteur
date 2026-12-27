#pragma once

#include "../ui/EditorHost.h"
#include "Lv2Uris.h"
#include <array>
#include <lv2/atom/forge.h>
#include <lv2/ui/ui.h>
#include <lv2/urid/urid.h>
#include <memory>
#include <string>
#include <vector>

namespace batteur::lv2 {

/**
 * @brief Headless EditorHost implementation communicating with Lv2Plugin over
 *        LV2 control ports and atom:eventTransfer messages.
 */
class Lv2UiBridge final : public plugin::EditorHost {
public:
    Lv2UiBridge(LV2_URID_Map* map, LV2UI_Write_Function write, LV2UI_Controller controller,
        const LV2UI_Touch* touch = nullptr);

    void setUiActive(bool active);
    void requestSnapshot();
    void portEvent(uint32_t port, uint32_t size, uint32_t format, const void* data);

    // plugin::EditorHost
    const char* formatName() const override { return "LV2 plugin"; }
    const std::vector<plugin::BundledBeat>& bundledBeats() const override;
    std::shared_ptr<const plugin::BeatInfo> beatInfo() const override { return beatInfo_; }
    plugin::BeatStatus beatStatus() const override { return beatStatus_; }
    plugin::PlaybackState playbackState() const override { return playback_; }
    size_t drainHits(plugin::HitEvent* out, size_t maxCount) override;
    bool hasParam(plugin::ParamId id) const override;
    float paramValue(plugin::ParamId id) const override;
    void beginEdit(plugin::ParamId id) override;
    void setParam(plugin::ParamId id, float value) override;
    void endEdit(plugin::ParamId id) override;
    void resetTempoToBeat() override;
    void triggerAction(plugin::Action action) override;
    void loadBundledBeat(std::string_view id) override;
    void loadBeatFile(std::string_view path) override;
    void cancelPendingBeat() override;

private:
    int portOfParam(plugin::ParamId id) const noexcept;
    void sendPatchSetString(LV2_URID prop, std::string_view value, bool asPath);
    void sendPatchGet();
    void sendEmptyObject(LV2_URID otype);
    void sendUiActiveAtom(bool active);
    void sendActionAtom(plugin::Action action);
    void receiveAtom(const LV2_Atom& atom);
    void receiveBeatInfoChunk(const void* data, uint32_t size);

    LV2UI_Write_Function write_ = nullptr;
    LV2UI_Controller controller_ = nullptr;
    const LV2UI_Touch* touch_ = nullptr;
    Uris uris_;
    LV2_Atom_Forge forge_ {};

    std::array<float, plugin::kParamCount> params_ {};
    std::shared_ptr<const plugin::BeatInfo> beatInfo_;
    plugin::BeatStatus beatStatus_;
    plugin::PlaybackState playback_;
    std::vector<plugin::HitEvent> hits_;

    std::string beatInfoBlob_;
    uint32_t beatInfoSerial_ = 0;
};

} // namespace batteur::lv2
