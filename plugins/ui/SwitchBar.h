#pragma once

#include "../core/Types.h"
#include "GestureLogic.h"
#include <functional>
#include <vector>
#include <visage/ui.h>

namespace batteur::ui {

class SwitchBar : public visage::Frame {
public:
    SwitchBar();

    void setScale(float scale);
    void updateState(plugin::Status status, int partIndex,
        const std::vector<plugin::PartInfo>& parts,
        bool hasBreak, bool mainPressed, bool accentPressed, bool breakPressed,
        double heldSeconds, double effectiveBpm = plugin::kDefaultTempo);

    std::function<void(bool down)> onMain;
    std::function<void(bool down)> onAccent;
    std::function<void(bool down)> onBreak;

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;
    void mouseDown(const visage::MouseEvent& event) override;
    void mouseUp(const visage::MouseEvent& event) override;

private:
    enum class Target { None, Main, Accent, Break };
    Target targetAt(float x, float y) const noexcept;
    void drawMain(visage::Canvas& canvas, const visage::Bounds& b);
    void drawSecondary(visage::Canvas& canvas, const visage::Bounds& b,
        const std::string& label, const std::string& hint, const std::string& key, bool pressed);

    float scale_ = 1.0f;
    plugin::Status status_ = plugin::Status::Stopped;
    int numParts_ = 0;
    MainSwitchView mainView_;
    bool hasBreak_ = false;
    bool mainPressed_ = false;
    bool accentPressed_ = false;
    bool breakPressed_ = false;
    Target pointerTarget_ = Target::None;

    visage::Bounds mainBounds_;
    visage::Bounds accentBounds_;
    visage::Bounds breakBounds_;
};

} // namespace batteur::ui
