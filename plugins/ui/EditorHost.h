#pragma once

#include "../core/BundledBeats.h"
#include "../core/Types.h"
#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

namespace batteur::plugin {

/// Interface between the future Visage plugin editor and a plugin format
/// (LV2 UI over atom messages, or CLAP GUI directly talking to Core).
///
/// Modeled on sfizz-ui's EditorHost.h and designed to drive a native UI
/// echoing the web interface (circular bar dial, beat library grouped by
/// family, parts strip, tempo controls, and single-switch gesture pad).
class EditorHost {
public:
    virtual ~EditorHost() = default;

    virtual const char* formatName() const = 0;

    virtual const std::vector<BundledBeat>& bundledBeats() const = 0;
    virtual std::shared_ptr<const BeatInfo> beatInfo() const = 0;
    virtual BeatStatus beatStatus() const = 0;
    virtual PlaybackState playbackState() const = 0;
    virtual size_t drainHits(HitEvent* out, size_t maxCount) = 0;

    virtual bool hasParam(ParamId) const { return true; }
    virtual bool isStandalone() const { return false; }
    virtual float paramValue(ParamId id) const = 0;
    virtual void beginEdit(ParamId id) = 0;
    virtual void setParam(ParamId id, float value) = 0;
    virtual void endEdit(ParamId id) = 0;
    virtual void resetTempoToBeat() = 0;

    virtual void triggerAction(Action action) = 0;
    virtual void loadBundledBeat(std::string_view id) = 0;
    virtual void loadBeatFile(std::string_view path) = 0;
    virtual void cancelPendingBeat() = 0;
};

inline void editParam(EditorHost& host, ParamId id, float value)
{
    host.beginEdit(id);
    host.setParam(id, value);
    host.endEdit(id);
}

} // namespace batteur::plugin
