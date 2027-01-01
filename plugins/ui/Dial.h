#pragma once

#include "DialModel.h"
#include "Widgets.h"
#include <array>
#include <functional>
#include <string>
#include <visage/ui.h>

namespace batteur::ui {

class DialFrame : public visage::Frame {
public:
    DialFrame();

    void setScale(float scale);
    void setBeat(const plugin::BeatInfo& beat);
    void setFeel(const Settings& feel, double nowSec);
    void setState(const plugin::PlaybackState& state, double nowSec);
    void addHit(const plugin::HitEvent& hit, double nowSec);
    void setCenterText(std::string status, std::string subtext);
    /// Shown instead of the center text, unless it is empty
    void setHint(std::string hint);
    void tick(double nowSec);

    bool shouldAnimate() const noexcept { return model_.shouldAnimate(); }

    std::function<void()> onStop;

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;

private:
    void measureLabels(float radiusScale, float dpiScale);
    void drawDot(visage::Canvas& canvas, float cx, float cy, float R, const DialDot& dot);

    DialModel model_;
    std::array<LabelSpan, 5> labelSpans_ {};
    std::array<std::vector<float>, 5> letterWidths_ {};
    float labelFontSize_ = 0.06f;
    float measuredR_ = 0.0f;
    float scale_ = 1.0f;
    double nowSec_ = 0.0;
    std::string statusText_ = "Ready";
    std::string subtext_;
    std::string hint_;
    OutlineButton stopButton_;
};

} // namespace batteur::ui
