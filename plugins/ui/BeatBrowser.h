#pragma once

#include "../core/BundledBeats.h"
#include "../core/Types.h"
#include "GestureLogic.h"
#include "Widgets.h"
#include <functional>
#include <string>
#include <vector>
#include <visage/ui.h>

namespace batteur::ui {

class BeatBrowser : public visage::Frame {
public:
    BeatBrowser();

    void setScale(float scale);
    void setBeats(const std::vector<plugin::BundledBeat>& beats);
    void setStatus(const plugin::BeatStatus& status, bool playing);
    void scrollToActive();

    std::function<void(const std::string& id)> onSelectBeat;
    std::function<void()> onOpenFile;

protected:
    void draw(visage::Canvas& canvas) override;
    void resized() override;
    void mouseMove(const visage::MouseEvent& event) override;
    void mouseExit(const visage::MouseEvent&) override;
    void mouseDown(const visage::MouseEvent& event) override;
    bool mouseWheel(const visage::MouseEvent& event) override;

private:
    struct Row {
        bool isHeader = false;
        std::string title;
        std::string details;
        std::string id;
        float y = 0.0f;
        float h = 0.0f;
    };

    void rebuildRows();
    int hitTest(float x, float y) const noexcept;
    void clampScroll() noexcept;

    float scale_ = 1.0f;
    std::vector<BeatFamilyGroup> groups_;
    std::vector<Row> rows_;
    float contentHeight_ = 0.0f;
    float scrollY_ = 0.0f;
    int hoveredRow_ = -1;
    std::string activeId_;
    std::string pendingId_;
    bool playing_ = false;
    OutlineButton openBtn_;
};

} // namespace batteur::ui
