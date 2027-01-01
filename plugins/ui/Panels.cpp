#include "Panels.h"
#include "../platform/Desktop.h"
#include "GestureLogic.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace batteur::ui {

using visage::Canvas;
using visage::Font;

// --- HeaderBar ---

HeaderBar::HeaderBar(bool standalone)
    : standalone_(standalone)
    , midiBtn_("MIDI")
    , audioBtn_("Audio")
    , settingsBtn_("Settings")
{
    if (standalone_) {
        addChild(midiBtn_);
        addChild(audioBtn_);
        midiBtn_.onClick = [this] {
            if (onMidi) onMidi();
        };
        audioBtn_.onClick = [this] {
            if (onAudio) onAudio();
        };
    } else {
        addChild(settingsBtn_);
        settingsBtn_.onClick = [this] {
            if (onSettings) onSettings();
        };
    }
}

void HeaderBar::setScale(float scale)
{
    scale_ = scale;
    midiBtn_.setScale(scale);
    audioBtn_.setScale(scale);
    settingsBtn_.setScale(scale);
    resized();
    redraw();
}

void HeaderBar::setMidiInfo(bool connected, const std::string& label, bool flash)
{
    if (!standalone_)
        return;

    midiBtn_.setLight(connected, flash);
    midiBtn_.setLabel(label.empty() ? "MIDI" : ("MIDI: " + label));
    resized();
}

void HeaderBar::resized()
{
    const float h = 38.0f * scale_;
    const float w = width();
    if (standalone_) {
        const float audioW = std::max(72.0f * scale_, audioBtn_.preferredWidth());
        audioBtn_.setBounds(w - audioW, 0.0f, audioW, h);
        const float midiW = std::min(220.0f * scale_, std::max(76.0f * scale_, midiBtn_.preferredWidth()));
        midiBtn_.setBounds(w - audioW - 8.0f * scale_ - midiW, 0.0f, midiW, h);
    } else {
        const float sw = std::max(90.0f * scale_, settingsBtn_.preferredWidth());
        settingsBtn_.setBounds(w - sw, 0.0f, sw, h);
    }
}

void HeaderBar::mouseDown(const visage::MouseEvent& event)
{
    if (event.isLeftButton() && aboutLink_.contains(event.position.x, event.position.y) && onAbout)
        onAbout();
}

void HeaderBar::draw(Canvas& canvas)
{
    const Font titleFont = makeFont(Weight::SemiBold, 18.0f * scale_, canvas.dpiScale());
    const Font subFont = makeFont(Weight::Regular, 13.5f * scale_, canvas.dpiScale());

    canvas.setColor(theme::kText);
    canvas.text("batteur", titleFont, Font::kLeft, 0.0f, 0.0f, 180.0f * scale_, 24.0f * scale_);

    canvas.setColor(theme::kSoft);
    canvas.text("A drummer that follows your lead.", subFont, Font::kLeft, 0.0f, 24.0f * scale_, 260.0f * scale_, 19.0f * scale_);

    const std::string aboutText = "About and credits";
    const float aboutW = textWidth(aboutText, subFont) + 2.0f * scale_;
    const float aboutY = 43.0f * scale_;
    aboutLink_ = visage::Bounds(0.0f, aboutY, aboutW, 19.0f * scale_);
    canvas.text(aboutText, subFont, Font::kLeft, 0.0f, aboutY, aboutW, 19.0f * scale_);
    canvas.segment(0.0f, aboutY + 17.5f * scale_, aboutW - 2.0f * scale_, aboutY + 17.5f * scale_, 1.0f * scale_, false);
}

// --- SoundOrSyncPanel ---

SoundOrSyncPanel::SoundOrSyncPanel(plugin::EditorHost& host, StandaloneSettings* standalone)
    : host_(host)
    , standalone_(standalone)
    , volumeSlider_(0.0f, 1.0f, 0.01f)
    , tempoSyncToggle_("Host tempo")
    , transportSyncToggle_("Host transport")
{
    if (standalone_) {
        addChild(volumeSlider_);
        addChild(kitSelect_);
        volumeSlider_.setValue(standalone_->volume());
        volumeSlider_.onChange = [this](float v) {
            if (standalone_)
                standalone_->setVolume(v);
        };
        kitSelect_.onOpenMenu = [this](SelectBox& box, const std::vector<SelectBox::Option>& opts) {
            if (onOpenMenu)
                onOpenMenu(box, opts);
        };
        refresh();
    } else {
        addChild(tempoSyncToggle_);
        addChild(transportSyncToggle_);
        tempoSyncToggle_.onToggle = [this](bool on) {
            plugin::editParam(host_, plugin::ParamId::TempoSync, on ? 1.0f : 0.0f);
        };
        transportSyncToggle_.onToggle = [this](bool on) {
            plugin::editParam(host_, plugin::ParamId::TransportSync, on ? 1.0f : 0.0f);
        };
        refresh();
    }
}

void SoundOrSyncPanel::setScale(float scale)
{
    scale_ = scale;
    volumeSlider_.setScale(scale);
    kitSelect_.setScale(scale);
    tempoSyncToggle_.setScale(scale);
    transportSyncToggle_.setScale(scale);
    resized();
    redraw();
}

void SoundOrSyncPanel::refresh()
{
    if (standalone_) {
        volumeSlider_.setValue(standalone_->volume());
        std::vector<SelectBox::Option> opts;
        for (const auto& kit : standalone_->kits())
            opts.push_back({ kit.id, kit.name });

        opts.push_back({ "__load_sfz__", "Load SFZ\u2026" });
        opts.push_back({ "__download_kits__", "Download kits\u2026" });
        kitSelect_.setOptions(opts);
        const std::string curId = standalone_->currentKitId();
        kitSelect_.setSelectedId(curId);
        if (curId.empty()) {
            const std::string path = standalone_->sfzPath();
            const size_t slash = path.find_last_of("/\\");
            kitSelect_.setLabel(slash == std::string::npos ? (path.empty() ? "No kit" : path) : path.substr(slash + 1));
        }

        const bool loading = standalone_->kitLoading();
        const std::string err = standalone_->kitError();
        if (loading != kitLoading_ || err != kitError_) {
            kitLoading_ = loading;
            kitError_ = err;
            redraw();
        }
    } else {
        tempoSyncToggle_.setChecked(host_.paramValue(plugin::ParamId::TempoSync) >= 0.5f);
        transportSyncToggle_.setChecked(host_.paramValue(plugin::ParamId::TransportSync) >= 0.5f);
    }
}

void SoundOrSyncPanel::resized()
{
    const float w = width();
    if (standalone_) {
        const float labelW = 68.0f * scale_;
        volumeSlider_.setBounds(labelW, 0.0f, std::max(40.0f, w - labelW), 28.0f * scale_);
        kitSelect_.setBounds(labelW, 38.0f * scale_, std::max(40.0f, w - labelW), 36.0f * scale_);
    } else {
        tempoSyncToggle_.setBounds(0.0f, 6.0f * scale_, w, 28.0f * scale_);
        transportSyncToggle_.setBounds(0.0f, 40.0f * scale_, w, 28.0f * scale_);
    }
}

void SoundOrSyncPanel::draw(Canvas& canvas)
{
    if (!standalone_)
        return;

    const Font lf = makeFont(Weight::Regular, 14.0f * scale_, canvas.dpiScale());
    canvas.setColor(theme::kSoft);
    canvas.text("Volume", lf, Font::kLeft, 0.0f, 0.0f, 64.0f * scale_, 28.0f * scale_);
    canvas.text("Drum kit", lf, Font::kLeft, 0.0f, 38.0f * scale_, 64.0f * scale_, 36.0f * scale_);

    if (kitLoading_) {
        canvas.text("Loading kit\u2026", lf, Font::kLeft, 68.0f * scale_, 78.0f * scale_, width() - 68.0f * scale_, 18.0f * scale_);
    } else if (!kitError_.empty()) {
        canvas.setColor(theme::kKick);
        canvas.text(elideText(kitError_, lf, width() - 68.0f * scale_), lf, Font::kLeft,
            68.0f * scale_, 78.0f * scale_, width() - 68.0f * scale_, 18.0f * scale_);
    }
}

// --- Modal Dialogs ---

namespace {

    class AboutDialog final : public DialogFrame {
    public:
        AboutDialog(std::shared_ptr<const plugin::BeatInfo> beat, size_t numBeats, float scale)
            : DialogFrame("A drummer that follows your lead")
            , beat_(std::move(beat))
            , numBeats_(numBeats)
        {
            setScale(scale);
        }

        float preferredHeight(float width, float dpiScale) const override
        {
            return kTop * scale_ + paintContent(nullptr, 0.0f, width - 48.0f * scale_, dpiScale) + footerHeight();
        }

    protected:
        void draw(Canvas& canvas) override
        {
            DialogFrame::draw(canvas);
            const float top = kTop * scale_;
            const float viewH = std::max(0.0f, height() - top - footerHeight());
            const float contentW = width() - 48.0f * scale_;

            // The dialog fits its content, unless the window is too small
            canvas.saveState();
            canvas.trimClampBounds(0.0f, top, width(), viewH);
            const float contentH = paintContent(&canvas, top - scroll_, contentW, canvas.dpiScale());
            canvas.restoreState();

            maxScroll_ = std::max(0.0f, contentH - viewH);
            if (maxScroll_ > 1.0f && viewH > 0.0f) {
                const float thumbH = std::max(28.0f * scale_, viewH * viewH / contentH);
                const float thumbY = top + (viewH - thumbH) * std::min(1.0f, scroll_ / maxScroll_);
                canvas.setColor(theme::kGroove);
                canvas.roundedRectangle(width() - 12.0f * scale_, thumbY, 4.5f * scale_, thumbH, 2.0f * scale_);
            }
        }

        bool mouseWheel(const visage::MouseEvent& event) override
        {
            scroll_ = std::clamp(scroll_ - event.wheel_delta_y * 28.0f * scale_, 0.0f, maxScroll_);
            hoveredLink_ = -1;
            setCursorStyle(visage::MouseCursor::Arrow);
            redraw();
            return true;
        }

        void mouseMove(const visage::MouseEvent& event) override
        {
            const int idx = hitLink(event.position.x, event.position.y);
            if (idx != hoveredLink_) {
                hoveredLink_ = idx;
                setCursorStyle(idx >= 0 ? visage::MouseCursor::Pointing : visage::MouseCursor::Arrow);
                redraw();
            }
        }

        void mouseExit(const visage::MouseEvent&) override
        {
            if (hoveredLink_ != -1) {
                hoveredLink_ = -1;
                setCursorStyle(visage::MouseCursor::Arrow);
                redraw();
            }
        }

        void mouseDown(const visage::MouseEvent& event) override
        {
            if (event.isLeftButton()) {
                const int idx = hitLink(event.position.x, event.position.y);
                if (idx >= 0)
                    platform::openUrl(links_[static_cast<size_t>(idx)].url);
            }
        }

        void resized() override
        {
            DialogFrame::resized();
            scroll_ = 0.0f;
            hoveredLink_ = -1;
            setCursorStyle(visage::MouseCursor::Arrow);
        }

    private:
        struct LinkRegion {
            visage::Bounds bounds;
            std::string url;
        };

        static constexpr float kTop = 62.0f;

        int hitLink(float px, float py) const
        {
            if (py < kTop * scale_ || py > height() - footerHeight())
                return -1;

            for (size_t i = 0; i < links_.size(); ++i) {
                if (links_[i].bounds.contains(px, py))
                    return static_cast<int>(i);
            }
            return -1;
        }

        /// Returns the height of the text, and only measures it without a canvas.
        float paintContent(Canvas* canvas, float top, float maxW, float dpiScale) const
        {
            if (canvas)
                links_.clear();

            const Font body = makeFont(Weight::Regular, 14.0f * scale_, dpiScale);
            const Font bold = makeFont(Weight::SemiBold, 14.0f * scale_, dpiScale);
            const float x = 24.0f * scale_;
            const float lineH = 20.0f * scale_;
            const float gap = 10.0f * scale_;
            float y = top;

            auto drawParagraph = [&](const std::string& text, uint32_t color = theme::kSoft, bool semi = false) {
                const Font& f = semi ? bold : body;
                if (canvas)
                    canvas->setColor(color);

                for (const auto& line : wrapText(text, f, maxW)) {
                    if (canvas)
                        canvas->text(line, f, Font::kLeft, x, y, maxW, lineH);

                    y += lineH;
                }
                y += gap;
            };

            auto drawLink = [&](const std::string& text, const std::string& url) {
                if (canvas)
                    canvas->setColor(static_cast<int>(links_.size()) == hoveredLink_ ? theme::kText : theme::kSoft);

                const float startY = y;
                float maxRight = x;
                for (const auto& line : wrapText(text, body, maxW)) {
                    const float lw = textWidth(line, body);
                    maxRight = std::max(maxRight, x + lw);
                    if (canvas) {
                        canvas->text(line, body, Font::kLeft, x, y, maxW, lineH);
                        canvas->segment(x, y + lineH - 2.0f * scale_, x + lw, y + lineH - 2.0f * scale_, 1.0f * scale_, false);
                    }
                    y += lineH;
                }
                if (canvas)
                    links_.push_back({ visage::Bounds(x, startY, maxRight - x, y - startY), url });

                y += gap;
            };

            drawParagraph("Pick a beat, press the switch, and play along: it brings the fills, the changes and the ending when you ask.", theme::kText);
            drawParagraph("Drums: AVL Drumkits Balanced, made from the AVL Drumkits by Glen MacArthur (CC BY-SA 3.0), played by sfizz.");
            drawLink("Download kits on GitHub", kKitsUrl);
            drawParagraph("Bundled beats: " + std::to_string(numBeats_) + " beats (Groove MIDI Dataset excerpts by Google LLC, CC BY 4.0).");

            if (beat_) {
                y += 4.0f * scale_;
                std::string meta = formatBeatTitle(beat_->name) + " \u2014 "
                    + std::to_string(beat_->timeNum) + "/" + std::to_string(beat_->timeDenom)
                    + ", " + std::to_string(static_cast<int>(std::lround(beat_->bpm))) + " BPM"
                    + ", " + std::to_string(beat_->parts.size()) + " part(s)";
                if (beat_->hasIntro) meta += ", intro";
                if (beat_->hasBreak) meta += ", break";
                if (beat_->hasEnding) meta += ", ending";
                drawParagraph(meta, theme::kText, true);

                if (!beat_->author.empty() || !beat_->license.empty())
                    drawParagraph((beat_->author.empty() ? "" : beat_->author + "  ") + beat_->license);

                if (!beat_->comment.empty())
                    drawParagraph(beat_->comment);
            }
            return y - gap - top;
        }

        std::shared_ptr<const plugin::BeatInfo> beat_;
        size_t numBeats_ = 0;
        float scroll_ = 0.0f;
        float maxScroll_ = 0.0f;
        mutable std::vector<LinkRegion> links_;
        int hoveredLink_ = -1;
    };

    class MidiDialog final : public DialogFrame {
    public:
        MidiDialog(StandaloneSettings& standalone, ModalOverlay& overlay, float scale)
            : DialogFrame("MIDI control")
            , standalone_(standalone)
            , overlay_(overlay)
        {
            addChild(deviceSelect_);
            deviceSelect_.onOpenMenu = [this](SelectBox& box, const std::vector<SelectBox::Option>&) {
                box.openMenuIn(overlay_, [this](const std::string& id) {
                    standalone_.chooseMidiDevice(id);
                    refresh();
                });
            };

            static constexpr const char* kLabels[kNumControls] = {
                "Main switch", "Accent switch", "Break switch", "Tap tempo",
                "Simpler to busier", "Softer to harder", "Looser to tighter"
            };
            for (size_t i = 0; i < kNumControls; ++i) {
                labels_[i] = kLabels[i];
                learnBtns_[i].setLabel("Learn");
                clearBtns_[i].setLabel("Clear");
                learnBtns_[i].setScale(scale);
                clearBtns_[i].setScale(scale);
                addChild(learnBtns_[i]);
                addChild(clearBtns_[i]);
                const auto ctrl = static_cast<StandaloneSettings::MidiControl>(i);
                learnBtns_[i].onClick = [this, ctrl] {
                    if (standalone_.isLearningMidi(ctrl))
                        standalone_.cancelMidiLearn();
                    else
                        standalone_.beginMidiLearn(ctrl);

                    refresh();
                };
                clearBtns_[i].onClick = [this, ctrl] {
                    standalone_.clearMidiMapping(ctrl);
                    refresh();
                };
            }
            for (size_t i = 0; i < kNumSliders; ++i) {
                setUpRange(fromSelects_[i], sliderAt(i), &StandaloneSettings::MidiRange::from, scale);
                setUpRange(toSelects_[i], sliderAt(i), &StandaloneSettings::MidiRange::to, scale);
            }
            deviceSelect_.setScale(scale);
            setScale(scale);
            refresh();
        }

        ~MidiDialog() override { standalone_.cancelMidiLearn(); }

        void onDismiss() override { standalone_.cancelMidiLearn(); }

        float preferredWidth() const override { return 660.0f * scale_; }

        float preferredHeight(float width, float dpiScale) const override
        {
            const Font f = makeFont(Weight::Regular, 14.0f * scale_, dpiScale);
            const auto lines = wrapText(kNote, f, width - 48.0f * scale_);
            return kNoteTop * scale_ + static_cast<float>(lines.size()) * kNoteLineH * scale_ + footerHeight();
        }

        void refresh() override
        {
            const auto choices = standalone_.midiDeviceChoices();
            const std::string deviceName = standalone_.currentMidiDeviceName();
            const size_t activity = standalone_.midiActivityCount();
            int learnMask = 0;
            std::string descKey;
            for (size_t i = 0; i < kNumControls; ++i) {
                const auto ctrl = static_cast<StandaloneSettings::MidiControl>(i);
                if (standalone_.isLearningMidi(ctrl))
                    learnMask |= (1 << i);

                descKey += standalone_.midiMappingDescription(ctrl);
                descKey += '\n';
            }

            const bool changed = !initialized_
                || activity != lastActivity_
                || learnMask != lastLearnMask_
                || descKey != lastDescKey_
                || deviceName != lastDeviceName_
                || choices.size() != lastChoiceCount_;
            if (!changed)
                return;

            initialized_ = true;
            lastActivity_ = activity;
            lastLearnMask_ = learnMask;
            lastDescKey_ = std::move(descKey);
            lastDeviceName_ = deviceName;
            lastChoiceCount_ = choices.size();

            std::vector<SelectBox::Option> opts;
            std::string selectedId;
            for (const auto& c : choices) {
                opts.push_back({ c.id, c.name });
                if (c.current)
                    selectedId = c.id;
            }
            deviceSelect_.setOptions(opts);
            deviceSelect_.setSelectedId(selectedId);
            deviceSelect_.setLabel(deviceName);

            for (size_t i = 0; i < kNumSliders; ++i) {
                const bool isShown = hasRange(sliderAt(i));
                fromSelects_[i].setVisible(isShown);
                toSelects_[i].setVisible(isShown);
                const auto range = standalone_.midiRange(sliderAt(i));
                fromSelects_[i].setSelectedId(std::to_string(range.from));
                toSelects_[i].setSelectedId(std::to_string(range.to));
            }

            for (size_t i = 0; i < kNumControls; ++i) {
                const auto ctrl = static_cast<StandaloneSettings::MidiControl>(i);
                const bool learning = (learnMask & (1 << i)) != 0;
                learnBtns_[i].setLabel(learning ? "Cancel" : "Learn");
                clearBtns_[i].setVisible(!learning && standalone_.hasMidiMapping(ctrl));
            }
            redraw();
        }

    protected:
        void resized() override
        {
            DialogFrame::resized();
            const float x = 24.0f * scale_;
            deviceSelect_.setBounds(x + 48.0f * scale_, 62.0f * scale_, 320.0f * scale_, 34.0f * scale_);

            float y = kRowsTop * scale_;
            const float rowH = kRowH * scale_;
            const float right = width() - 24.0f * scale_;
            for (size_t i = 0; i < kNumControls; ++i) {
                const float clearW = 70.0f * scale_;
                const float learnW = 82.0f * scale_;
                clearBtns_[i].setBounds(right - clearW, y + 3.0f * scale_, clearW, kButtonH * scale_);
                learnBtns_[i].setBounds(right - clearW - 8.0f * scale_ - learnW, y + 3.0f * scale_, learnW, kButtonH * scale_);
                if (i >= kNumControls - kNumSliders) {
                    const size_t slider = i - (kNumControls - kNumSliders);
                    const float selectW = kSelectW * scale_;
                    fromSelects_[slider].setBounds(kRangeX * scale_, y + 3.0f * scale_, selectW, kButtonH * scale_);
                    toSelects_[slider].setBounds(kRangeX * scale_ + selectW + kToW * scale_, y + 3.0f * scale_, selectW, kButtonH * scale_);
                }
                y += rowH;
            }
        }

        void draw(Canvas& canvas) override
        {
            DialogFrame::draw(canvas);
            const Font lf = makeFont(Weight::Regular, 14.0f * scale_, canvas.dpiScale());
            const Font bf = makeFont(Weight::SemiBold, 14.0f * scale_, canvas.dpiScale());
            const float x = 24.0f * scale_;

            canvas.setColor(theme::kSoft);
            canvas.text("Input", lf, Font::kLeft, x, 62.0f * scale_, 48.0f * scale_, 34.0f * scale_);

            float y = kRowsTop * scale_;
            const float rowH = kRowH * scale_;
            for (size_t i = 0; i < kNumControls; ++i) {
                canvas.setColor(theme::kGroove);
                canvas.rectangle(x, y, width() - 48.0f * scale_, 1.0f * scale_);

                const auto ctrl = static_cast<StandaloneSettings::MidiControl>(i);
                const bool learning = standalone_.isLearningMidi(ctrl);
                const std::string desc = !learning ? standalone_.midiMappingDescription(ctrl)
                    : i < kNumControls - kNumSliders ? "Press your pedal or a key\u2026"
                                                     : "Move your pedal, wheel or knob\u2026";

                canvas.setColor(theme::kText);
                canvas.text(labels_[i], bf, Font::kLeft, x, y, 130.0f * scale_, rowH);
                canvas.setColor(learning ? theme::kCymbals : theme::kSoft);
                canvas.text(elideText(desc, lf, 220.0f * scale_), lf, Font::kLeft, x + 134.0f * scale_, y, 220.0f * scale_, rowH);
                if (hasRange(ctrl))
                    canvas.text("to", lf, Font::kCenter, (kRangeX + kSelectW) * scale_, y, kToW * scale_, rowH);

                y += rowH;
            }

            const std::string last = standalone_.lastMidiMessage();
            canvas.setColor(theme::kSoft);
            canvas.text(last.empty() ? "Waiting for a message." : ("Last message: " + last),
                lf, Font::kLeft, x, y + 6.0f * scale_, width() - 48.0f * scale_, 22.0f * scale_);

            y = kNoteTop * scale_;
            const float noteW = width() - 48.0f * scale_;
            for (const auto& line : wrapText(kNote, lf, noteW)) {
                canvas.text(line, lf, Font::kLeft, x, y, noteW, kNoteLineH * scale_);
                y += kNoteLineH * scale_;
            }
        }

    private:
        using Control = StandaloneSettings::MidiControl;
        static constexpr size_t kNumControls = static_cast<size_t>(Control::kCount);
        static constexpr size_t kNumSliders = 3; // The last ones
        static constexpr float kRowsTop = 108.0f;
        static constexpr float kRowH = 34.0f;
        static constexpr float kButtonH = 28.0f;
        static constexpr float kRangeX = 282.0f;
        static constexpr float kToW = 20.0f;
        static constexpr float kSelectW = 84.0f;
        static constexpr float kNoteTop = kRowsTop + static_cast<float>(kNumControls) * kRowH + 34.0f;
        static constexpr float kNoteLineH = 20.0f;
        static constexpr const char* kNote = "To hold the switch, the pedal has to send a message when you release it too. "
                                             "Set it to \u201cmomentary\u201d if it has the choice.";

        static Control sliderAt(size_t index) noexcept { return static_cast<Control>(kNumControls - kNumSliders + index); }

        bool hasRange(Control control) const
        {
            return control >= Control::Busyness && standalone_.hasMidiMapping(control) && !standalone_.isLearningMidi(control);
        }

        void setUpRange(SelectBox& select, Control control, int StandaloneSettings::MidiRange::*end, float scale)
        {
            std::vector<SelectBox::Option> options;
            for (int percentage = -100; percentage <= 100; percentage += 10) {
                const char* sign = percentage < 0 ? "\u2212" : percentage > 0 ? "+" : "";
                options.push_back({ std::to_string(percentage), sign + std::to_string(std::abs(percentage)) + "%" });
            }
            select.setOptions(std::move(options));
            select.setScale(scale);
            addChild(select, false);
            select.onOpenMenu = [this, control, end](SelectBox& box, const std::vector<SelectBox::Option>&) {
                box.openMenuIn(overlay_, [this, control, end](const std::string& id) {
                    auto range = standalone_.midiRange(control);
                    range.*end = std::stoi(id);
                    standalone_.setMidiRange(control, range);
                    initialized_ = false; // The description is the same
                    refresh();
                });
            };
        }

        StandaloneSettings& standalone_;
        ModalOverlay& overlay_;
        SelectBox deviceSelect_;
        std::string labels_[kNumControls];
        OutlineButton learnBtns_[kNumControls];
        OutlineButton clearBtns_[kNumControls];
        SelectBox fromSelects_[kNumSliders];
        SelectBox toSelects_[kNumSliders];
        bool initialized_ = false;
        size_t lastActivity_ = 0;
        int lastLearnMask_ = -1;
        std::string lastDescKey_;
        std::string lastDeviceName_;
        size_t lastChoiceCount_ = 0;
    };

    class AudioDialog final : public DialogFrame {
    public:
        AudioDialog(StandaloneSettings& standalone, ModalOverlay& overlay, float scale)
            : DialogFrame("Audio device")
            , standalone_(standalone)
            , overlay_(overlay)
            , retryBtn_("Retry")
            , panicBtn_("Stop all sound")
        {
            static constexpr const char* kLabels[3] = { "System", "Output", "Buffer size" };
            for (size_t i = 0; i < 3; ++i) {
                labels_[i] = kLabels[i];
                selects_[i].setScale(scale);
                addChild(selects_[i]);
                const auto setting = static_cast<StandaloneSettings::AudioSetting>(i);
                selects_[i].onOpenMenu = [this, setting](SelectBox& box, const std::vector<SelectBox::Option>&) {
                    box.openMenuIn(overlay_, [this, setting](const std::string& id) {
                        standalone_.chooseAudio(setting, id);
                        refresh();
                    });
                };
            }
            retryBtn_.setScale(scale);
            panicBtn_.setScale(scale);
            addChild(retryBtn_);
            addChild(panicBtn_);
            retryBtn_.onClick = [this] {
                standalone_.retryAudio();
                refresh();
            };
            panicBtn_.onClick = [this] { standalone_.stopAllSound(); };
            setScale(scale);
            refresh();
        }

        void refresh() override
        {
            const bool running = standalone_.audioRunning();
            const std::string status = standalone_.audioStatus();
            const std::string details = standalone_.audioDetails();
            std::string namesKey;
            for (size_t i = 0; i < 3; ++i) {
                namesKey += standalone_.currentAudioName(static_cast<StandaloneSettings::AudioSetting>(i));
                namesKey += '\n';
            }
            const bool changed = !initialized_
                || running != lastRunning_
                || status != lastStatus_
                || details != lastDetails_
                || namesKey != lastNamesKey_;
            if (!changed)
                return;

            initialized_ = true;
            lastRunning_ = running;
            lastStatus_ = status;
            lastDetails_ = details;
            lastNamesKey_ = std::move(namesKey);

            for (size_t i = 0; i < 3; ++i) {
                const auto setting = static_cast<StandaloneSettings::AudioSetting>(i);
                std::vector<SelectBox::Option> opts;
                std::string selectedId;
                for (const auto& c : standalone_.audioChoices(setting)) {
                    opts.push_back({ c.id, c.name });
                    if (c.current)
                        selectedId = c.id;
                }
                selects_[i].setOptions(opts);
                selects_[i].setSelectedId(selectedId);
                selects_[i].setLabel(standalone_.currentAudioName(setting));
            }
            redraw();
        }

    protected:
        void resized() override
        {
            DialogFrame::resized();
            const float x = 140.0f * scale_;
            const float selW = width() - x - 24.0f * scale_;
            float y = 72.0f * scale_;
            for (size_t i = 0; i < 3; ++i) {
                selects_[i].setBounds(x, y, selW, 36.0f * scale_);
                y += 48.0f * scale_;
            }
            retryBtn_.setBounds(width() - 24.0f * scale_ - 90.0f * scale_, height() - 58.0f * scale_, 90.0f * scale_, 38.0f * scale_);
            panicBtn_.setBounds(width() - 24.0f * scale_ - 90.0f * scale_ - 10.0f * scale_ - 140.0f * scale_,
                height() - 58.0f * scale_, 140.0f * scale_, 38.0f * scale_);
        }

        void draw(Canvas& canvas) override
        {
            DialogFrame::draw(canvas);
            const Font lf = makeFont(Weight::Regular, 14.0f * scale_, canvas.dpiScale());
            const Font bf = makeFont(Weight::SemiBold, 14.0f * scale_, canvas.dpiScale());
            float y = 72.0f * scale_;
            for (size_t i = 0; i < 3; ++i) {
                canvas.setColor(theme::kSoft);
                canvas.text(labels_[i], lf, Font::kLeft, 24.0f * scale_, y, 108.0f * scale_, 36.0f * scale_);
                y += 48.0f * scale_;
            }
            canvas.setColor(standalone_.audioRunning() ? theme::kToms : theme::kKick);
            canvas.text(standalone_.audioStatus(), bf, Font::kLeft, 24.0f * scale_, y + 8.0f * scale_, width() - 48.0f * scale_, 22.0f * scale_);
            canvas.setColor(theme::kSoft);
            canvas.text(standalone_.audioDetails(), lf, Font::kLeft, 24.0f * scale_, y + 32.0f * scale_, width() - 48.0f * scale_, 22.0f * scale_);
        }

    private:
        StandaloneSettings& standalone_;
        ModalOverlay& overlay_;
        std::string labels_[3];
        SelectBox selects_[3];
        OutlineButton retryBtn_;
        OutlineButton panicBtn_;
        bool initialized_ = false;
        bool lastRunning_ = false;
        std::string lastStatus_;
        std::string lastDetails_;
        std::string lastNamesKey_;
    };

    class PluginSettingsDialog final : public DialogFrame {
    public:
        PluginSettingsDialog(plugin::EditorHost& host, int currentZoom, ModalOverlay& overlay,
            float scale, std::function<void(int)> onZoom)
            : DialogFrame("Settings")
            , host_(host)
            , overlay_(overlay)
            , midiTriggers_("MIDI trigger keyswitches (C0\u2013G#0)")
            , midiThru_("MIDI passthrough")
            , accentNoteSlider_(0.0f, 127.0f, 1.0f)
            , channelSlider_(0.0f, 15.0f, 1.0f)
            , onZoom_(std::move(onZoom))
        {
            midiTriggers_.setScale(scale);
            midiThru_.setScale(scale);
            accentNoteSlider_.setScale(scale);
            channelSlider_.setScale(scale);
            zoomSelect_.setScale(scale);

            addChild(midiTriggers_);
            addChild(midiThru_);
            addChild(accentNoteSlider_);
            hasChannel_ = host_.hasParam(plugin::ParamId::OutputChannel);
            if (hasChannel_)
                addChild(channelSlider_);

            addChild(zoomSelect_);

            midiTriggers_.setChecked(host_.paramValue(plugin::ParamId::MidiTriggers) >= 0.5f);
            midiTriggers_.onToggle = [this](bool on) {
                plugin::editParam(host_, plugin::ParamId::MidiTriggers, on ? 1.0f : 0.0f);
            };
            midiThru_.setChecked(host_.paramValue(plugin::ParamId::MidiPassthrough) >= 0.5f);
            midiThru_.onToggle = [this](bool on) {
                plugin::editParam(host_, plugin::ParamId::MidiPassthrough, on ? 1.0f : 0.0f);
            };
            accentNoteSlider_.setValue(host_.paramValue(plugin::ParamId::AccentNote));
            accentNoteSlider_.onBeginEdit = [this] { host_.beginEdit(plugin::ParamId::AccentNote); };
            accentNoteSlider_.onChange = [this](float v) {
                host_.setParam(plugin::ParamId::AccentNote, std::round(v));
                redraw();
            };
            accentNoteSlider_.onEndEdit = [this] { host_.endEdit(plugin::ParamId::AccentNote); };

            if (hasChannel_) {
                channelSlider_.setValue(host_.paramValue(plugin::ParamId::OutputChannel));
                channelSlider_.onBeginEdit = [this] { host_.beginEdit(plugin::ParamId::OutputChannel); };
                channelSlider_.onChange = [this](float v) {
                    host_.setParam(plugin::ParamId::OutputChannel, std::round(v));
                    redraw();
                };
                channelSlider_.onEndEdit = [this] { host_.endEdit(plugin::ParamId::OutputChannel); };
            }

            std::vector<SelectBox::Option> zoomOpts = {
                { "75", "75%" }, { "100", "100%" }, { "125", "125%" }, { "150", "150%" }
            };
            zoomSelect_.setOptions(zoomOpts);
            zoomSelect_.setSelectedId(std::to_string(currentZoom));
            zoomSelect_.setLabel(std::to_string(currentZoom) + "%");
            zoomSelect_.onOpenMenu = [this](SelectBox& box, const std::vector<SelectBox::Option>&) {
                box.openMenuIn(overlay_, [this](const std::string& id) {
                    const int z = std::atoi(id.c_str());
                    if (z > 0 && onZoom_) {
                        onZoom_(z);
                        zoomSelect_.setSelectedId(id);
                        zoomSelect_.setLabel(id + "%");
                    }
                });
            };
            setScale(scale);
        }

    protected:
        void resized() override
        {
            DialogFrame::resized();
            const float x = 24.0f * scale_;
            const float w = width() - 48.0f * scale_;
            midiTriggers_.setBounds(x, 66.0f * scale_, w, 30.0f * scale_);
            midiThru_.setBounds(x, 104.0f * scale_, w, 30.0f * scale_);
            accentNoteSlider_.setBounds(170.0f * scale_, 148.0f * scale_, w - 200.0f * scale_, 28.0f * scale_);
            float y = 188.0f * scale_;
            if (hasChannel_) {
                channelSlider_.setBounds(170.0f * scale_, y, w - 200.0f * scale_, 28.0f * scale_);
                y += 42.0f * scale_;
            }
            zoomSelect_.setBounds(170.0f * scale_, y, 120.0f * scale_, 36.0f * scale_);
        }

        void draw(Canvas& canvas) override
        {
            DialogFrame::draw(canvas);
            const Font lf = makeFont(Weight::Regular, 14.0f * scale_, canvas.dpiScale());
            const Font bf = makeFont(Weight::SemiBold, 14.0f * scale_, canvas.dpiScale());
            const float x = 24.0f * scale_;

            canvas.setColor(theme::kSoft);
            canvas.text("Fallback accent note", lf, Font::kLeft, x, 148.0f * scale_, 140.0f * scale_, 28.0f * scale_);
            canvas.setColor(theme::kText);
            canvas.text(std::to_string(static_cast<int>(std::lround(accentNoteSlider_.value()))),
                bf, Font::kRight, width() - 74.0f * scale_, 148.0f * scale_, 50.0f * scale_, 28.0f * scale_);

            float y = 188.0f * scale_;
            if (hasChannel_) {
                canvas.setColor(theme::kSoft);
                canvas.text("Output channel", lf, Font::kLeft, x, y, 140.0f * scale_, 28.0f * scale_);
                canvas.setColor(theme::kText);
                canvas.text(std::to_string(static_cast<int>(std::lround(channelSlider_.value())) + 1),
                    bf, Font::kRight, width() - 74.0f * scale_, y, 50.0f * scale_, 28.0f * scale_);
                y += 42.0f * scale_;
            }
            canvas.setColor(theme::kSoft);
            canvas.text("Interface scale", lf, Font::kLeft, x, y, 140.0f * scale_, 36.0f * scale_);
        }

    private:
        plugin::EditorHost& host_;
        ModalOverlay& overlay_;
        ToggleButton midiTriggers_;
        ToggleButton midiThru_;
        RangeSlider accentNoteSlider_;
        RangeSlider channelSlider_;
        SelectBox zoomSelect_;
        bool hasChannel_ = false;
        std::function<void(int)> onZoom_;
    };

} // namespace

std::unique_ptr<DialogFrame> createAboutDialog(
    const std::shared_ptr<const plugin::BeatInfo>& beat,
    size_t numBundledBeats,
    float scale,
    std::function<void()> onClose)
{
    auto dialog = std::make_unique<AboutDialog>(beat, numBundledBeats, scale);
    dialog->setOnClose(std::move(onClose));
    return dialog;
}

std::unique_ptr<DialogFrame> createMidiDialog(
    StandaloneSettings& standalone,
    ModalOverlay& overlay,
    float scale,
    std::function<void()> onClose)
{
    auto dialog = std::make_unique<MidiDialog>(standalone, overlay, scale);
    dialog->setOnClose(std::move(onClose));
    return dialog;
}

std::unique_ptr<DialogFrame> createAudioDialog(
    StandaloneSettings& standalone,
    ModalOverlay& overlay,
    float scale,
    std::function<void()> onClose)
{
    auto dialog = std::make_unique<AudioDialog>(standalone, overlay, scale);
    dialog->setOnClose(std::move(onClose));
    return dialog;
}

std::unique_ptr<DialogFrame> createPluginSettingsDialog(
    plugin::EditorHost& host,
    int currentZoom,
    ModalOverlay& overlay,
    float scale,
    std::function<void(int)> onZoom,
    std::function<void()> onClose)
{
    auto dialog = std::make_unique<PluginSettingsDialog>(host, currentZoom, overlay, scale, std::move(onZoom));
    dialog->setOnClose(std::move(onClose));
    return dialog;
}

} // namespace batteur::ui
