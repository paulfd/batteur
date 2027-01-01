#include "Editor.h"
#include "../platform/Desktop.h"
#include "../platform/Filesystem.h"
#include "../platform/Settings.h"
#include "BeatBrowser.h"
#include "Dial.h"
#include "GestureLogic.h"
#include "NowPanel.h"
#include "Panels.h"
#include "SwitchBar.h"
#include "TapTempo.h"
#include "Theme.h"
#include "Widgets.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>
#include <visage/app.h>

namespace batteur::ui {

namespace {

    constexpr float kDefaultWidth = 960.0f;
    constexpr float kDefaultHeight = 640.0f;
    constexpr float kMinWidth = 760.0f;
    constexpr float kMinHeight = 520.0f;

    using Clock = std::chrono::steady_clock;

    double nowSeconds() noexcept
    {
        return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
    }

    double nowMs() noexcept
    {
        return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
    }

    std::string lowercaseExt(const std::string& path)
    {
        const size_t dot = path.find_last_of('.');
        if (dot == std::string::npos)
            return {};

        std::string ext = path.substr(dot + 1);
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
            return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        });
        return ext;
    }

    class DropOverlay final : public visage::Frame {
    public:
        void show(std::string text, float scale)
        {
            text_ = std::move(text);
            scale_ = scale;
            setVisible(true);
            redraw();
        }

    protected:
        void draw(visage::Canvas& canvas) override
        {
            canvas.setColor(theme::withAlpha(theme::kBack, 0.85f));
            canvas.fill(0.0f, 0.0f, width(), height());
            canvas.setColor(theme::kCymbals);
            canvas.rectangleBorder(8.0f * scale_, 8.0f * scale_,
                width() - 16.0f * scale_, height() - 16.0f * scale_, 2.0f * scale_);
            const auto f = makeFont(Weight::SemiBold, 20.0f * scale_, canvas.dpiScale());
            canvas.setColor(theme::kText);
            canvas.text(text_, f, visage::Font::kCenter, 20.0f * scale_, 0.0f, width() - 40.0f * scale_, height());
        }

    private:
        std::string text_;
        float scale_ = 1.0f;
    };

    class Root final : public visage::Frame, private visage::EventTimer {
    public:
        Root(plugin::EditorHost& host, EditorState& state, StandaloneSettings* standalone)
            : host_(host)
            , state_(state)
            , standalone_(standalone)
            , header_(standalone != nullptr)
            , soundOrSync_(host, standalone)
        {
            if (state_.zoom == 0)
                state_.zoom = platform::defaultUiZoom();

            scale_ = static_cast<float>(state_.zoom) / 100.0f;
            setAcceptsKeystrokes(true);

            addChild(header_);
            addChild(nowPanel_);
            addChild(dial_);
            addChild(beatBrowser_);
            addChild(soundOrSync_);
            addChild(switchBar_);
            addChild(overlay_, false);
            addChild(dropOverlay_, false);

            beatBrowser_.setBeats(host_.bundledBeats());
            applyScale();
            wireCallbacks();
            refresh();
            beatBrowser_.scrollToActive();
            startTimer(16); // ~60 Hz
        }

        std::function<bool(int)> onZoom;
        std::function<void()> onTimer;
        std::function<void*()> nativeWindow;

        bool receivesDragDropFiles() override { return true; }

        std::string dragDropFileExtensionRegex() override
        {
            if (standalone_)
                return R"(\.([jJ][sS][oO][nN]|[sS][tT][yY]|[pP][rR][sS]|[sS][fF][zZ])$)";

            return R"(\.([jJ][sS][oO][nN]|[sS][tT][yY]|[pP][rR][sS])$)";
        }

        void dragFilesEnter(const std::vector<std::string>&) override
        {
            dropOverlay_.show(standalone_ ? "Drop a beat (.json, .sty, .prs) or drum kit (.sfz)"
                                          : "Drop a beat (.json, .sty, .prs)", scale_);
        }

        void dragFilesExit() override
        {
            dropOverlay_.setVisible(false);
        }

        void dropFiles(const std::vector<std::string>& paths) override
        {
            dropOverlay_.setVisible(false);
            for (const auto& path : paths) {
                const std::string ext = lowercaseExt(path);
                if (standalone_ && ext == "sfz")
                    standalone_->loadSfzFile(path);
                else if (ext == "json" || ext == "sty" || ext == "prs")
                    host_.loadBeatFile(path);
            }
        }

    protected:
        void draw(visage::Canvas& canvas) override
        {
            canvas.setColor(theme::kBack);
            canvas.fill(0.0f, 0.0f, width(), height());

            if (!errorText_.empty()) {
                const auto b = errorBounds_;
                canvas.setColor(theme::kErrorBg);
                canvas.roundedRectangle(b.x(), b.y(), b.width(), b.height(), 8.0f * scale_);
                const auto f = makeFont(Weight::SemiBold, 14.0f * scale_, canvas.dpiScale());
                canvas.setColor(theme::kErrorText);
                canvas.text(elideText(errorText_, f, b.width() - 28.0f * scale_),
                    f, visage::Font::kLeft, b.x() + 14.0f * scale_, b.y(), b.width() - 28.0f * scale_, b.height());
            }
        }

        void resized() override
        {
            layout();
        }

        void mouseDown(const visage::MouseEvent&) override
        {
            if (!overlay_.isOpen() && !nowPanel_.isEditingBpm())
                requestKeyboardFocus();
        }

        bool keyPress(const visage::KeyEvent& event) override
        {
            if (overlay_.isOpen())
                return false;

            if (nowPanel_.isEditingBpm())
                return false;

            if (event.isMainModifier() || event.isAltDown())
                return false;

            const auto code = event.keyCode();
            if (code == visage::KeyCode::Escape) {
                host_.triggerAction(plugin::Action::AllOff);
                return true;
            }
            if (event.isRepeat())
                return true;

            if (code == visage::KeyCode::Space) {
                handleSwitch(plugin::ParamId::MainSwitch, mainPressed_, true);
                return true;
            }
            if (code == visage::KeyCode::A) {
                handleSwitch(plugin::ParamId::AccentSwitch, accentPressed_, true);
                return true;
            }
            if (code == visage::KeyCode::B && beatInfo_ && beatInfo_->hasBreak) {
                handleSwitch(plugin::ParamId::BreakSwitch, breakPressed_, true);
                return true;
            }
            if (code == visage::KeyCode::T) {
                if (host_.paramValue(plugin::ParamId::TempoSync) >= 0.5f)
                    return true;

                nowPanel_.setTapPressedVisual(true);
                handleTap();
                return true;
            }
            return false;
        }

        bool keyRelease(const visage::KeyEvent& event) override
        {
            const auto code = event.keyCode();
            if (code == visage::KeyCode::Space) {
                handleSwitch(plugin::ParamId::MainSwitch, mainPressed_, false);
                return true;
            }
            if (code == visage::KeyCode::A) {
                handleSwitch(plugin::ParamId::AccentSwitch, accentPressed_, false);
                return true;
            }
            if (code == visage::KeyCode::B) {
                handleSwitch(plugin::ParamId::BreakSwitch, breakPressed_, false);
                return true;
            }
            if (code == visage::KeyCode::T) {
                nowPanel_.setTapPressedVisual(false);
                return true;
            }
            return false;
        }

    private:
        void wireCallbacks()
        {
            header_.onAbout = [this] {
                showFittedDialog(createAboutDialog(beatInfo_, host_.bundledBeats().size(), scale_, [this] { overlay_.close(); }));
            };
            header_.onMidi = [this] {
                if (!standalone_)
                    return;

                showFittedDialog(createMidiDialog(*standalone_, overlay_, scale_, [this] { overlay_.close(); }));
            };
            header_.onAudio = [this] {
                if (!standalone_)
                    return;

                overlay_.showDialog(
                    createAudioDialog(*standalone_, overlay_, scale_, [this] { overlay_.close(); }),
                    520.0f * scale_, 360.0f * scale_);
            };
            header_.onSettings = [this] {
                overlay_.showDialog(
                    createPluginSettingsDialog(host_, state_.zoom, overlay_, scale_,
                        [this](int z) {
                            if (onZoom && onZoom(z)) {
                                scale_ = static_cast<float>(z) / 100.0f;
                                platform::setDefaultUiZoom(z);
                                applyScale();
                            }
                        },
                        [this] { overlay_.close(); }),
                    500.0f * scale_, 360.0f * scale_);
            };

            nowPanel_.onBeginTempoEdit = [this] { host_.beginEdit(plugin::ParamId::Tempo); };
            nowPanel_.onTempoChange = [this](int bpm) {
                host_.setParam(plugin::ParamId::Tempo, static_cast<float>(bpm));
            };
            nowPanel_.onEndTempoEdit = [this] { host_.endEdit(plugin::ParamId::Tempo); };
            nowPanel_.onResetTempo = [this] {
                tapTempo_.reset();
                host_.resetTempoToBeat();
            };
            nowPanel_.onTap = [this] { handleTap(); };
            nowPanel_.onBeginFeelEdit = [this](plugin::ParamId id) { host_.beginEdit(id); };
            nowPanel_.onFeelChange = [this](plugin::ParamId id, float value) { host_.setParam(id, value); };
            nowPanel_.onEndFeelEdit = [this](plugin::ParamId id) { host_.endEdit(id); };

            dial_.onStop = [this] { host_.triggerAction(plugin::Action::AllOff); };

            beatBrowser_.onSelectBeat = [this](const std::string& id) {
                if (beatStatus_.idOrPath == id && beatStatus_.hasPending) {
                    host_.cancelPendingBeat();
                    return;
                }
                if (beatStatus_.idOrPath == id)
                    return;

                if (lastPlayback_.status == plugin::Status::Stopped)
                    tapTempo_.reset();

                host_.loadBundledBeat(id);
            };
            beatBrowser_.onOpenFile = [this] {
                openBeatFileDialog();
            };

            soundOrSync_.onOpenMenu = [this](SelectBox& box, const std::vector<SelectBox::Option>&) {
                box.openMenuIn(overlay_, [this](const std::string& id) {
                    if (!standalone_)
                        return;

                    if (id == "__load_sfz__")
                        openSfzFileDialog();
                    else if (id == "__download_kits__")
                        platform::openUrl(kKitsUrl);
                    else
                        standalone_->selectKit(id);
                });
            };

            overlay_.onClosed = [this] { requestKeyboardFocus(); };

            switchBar_.onMain = [this](bool down) { handleSwitch(plugin::ParamId::MainSwitch, mainPressed_, down); };
            switchBar_.onAccent = [this](bool down) { handleSwitch(plugin::ParamId::AccentSwitch, accentPressed_, down); };
            switchBar_.onBreak = [this](bool down) { handleSwitch(plugin::ParamId::BreakSwitch, breakPressed_, down); };
        }

        void showFittedDialog(std::unique_ptr<DialogFrame> dialog)
        {
            const float w = dialog->preferredWidth();
            const float h = dialog->preferredHeight(w, dpiScale());
            overlay_.showDialog(std::move(dialog), w, h);
        }

        void handleSwitch(plugin::ParamId id, bool& state, bool down)
        {
            if (state == down)
                return;

            state = down;
            if (id == plugin::ParamId::MainSwitch)
                mainDownTime_ = down ? nowSeconds() : 0.0;

            plugin::editParam(host_, id, down ? 1.0f : 0.0f);
        }

        void handleTap()
        {
            if (!beatInfo_ || host_.paramValue(plugin::ParamId::TempoSync) >= 0.5f)
                return;

            const int bpm = tapTempo_.tap(nowMs(), beatInfo_->timeNum, beatInfo_->timeDenom);
            if (bpm > 0)
                plugin::editParam(host_, plugin::ParamId::Tempo, static_cast<float>(bpm));
        }

        void updateErrorBanner()
        {
            const std::string nextErr = !beatError_.empty() ? beatError_ : uiError_;
            if (nextErr != errorText_) {
                errorText_ = nextErr;
                layout();
                redraw();
            }
        }

        void openBeatFileDialog()
        {
            uiError_.clear();
            updateErrorBanner();
            platform::FileDialog::Request req;
            req.kind = platform::FileDialog::Kind::Open;
            req.title = "Open beat file";
            req.extensions = { "json", "sty", "prs" };
            req.window = nativeWindow ? nativeWindow() : nullptr;
            fileDialog_.reset();
            fileDialog_ = std::make_unique<platform::FileDialog>(req, [this](const std::string& path) {
                host_.loadBeatFile(path);
            });
        }

        void openSfzFileDialog()
        {
            if (!standalone_)
                return;

            uiError_.clear();
            updateErrorBanner();
            platform::FileDialog::Request req;
            req.kind = platform::FileDialog::Kind::Open;
            req.title = "Open SFZ drum kit";
            req.extensions = { "sfz" };
            req.window = nativeWindow ? nativeWindow() : nullptr;
            fileDialog_.reset();
            fileDialog_ = std::make_unique<platform::FileDialog>(req, [this](const std::string& path) {
                if (standalone_)
                    standalone_->loadSfzFile(path);
            });
        }

        void applyScale()
        {
            header_.setScale(scale_);
            nowPanel_.setScale(scale_);
            dial_.setScale(scale_);
            beatBrowser_.setScale(scale_);
            soundOrSync_.setScale(scale_);
            switchBar_.setScale(scale_);
            overlay_.setScale(scale_);
            layout();
            redraw();
        }

        void layout()
        {
            const float w = width();
            const float h = height();
            const float padX = 32.0f * scale_;
            const float padTop = 22.0f * scale_;
            const float padBot = 24.0f * scale_;
            const float colGap = 28.0f * scale_;
            const float headerH = 66.0f * scale_;
            const float switchH = 98.0f * scale_;
            const float sideW = std::clamp(w * 0.24f, 210.0f * scale_, 260.0f * scale_);

            header_.setBounds(padX, padTop, w - 2.0f * padX, headerH);

            const float errorH = errorText_.empty() ? 0.0f : 40.0f * scale_;
            const float errorGap = errorText_.empty() ? 0.0f : 12.0f * scale_;
            const float switchY = h - padBot - switchH;
            errorBounds_ = visage::Bounds(padX, switchY - errorGap - errorH, w - 2.0f * padX, errorH);

            const float midTop = padTop + headerH + 12.0f * scale_;
            const float midBot = errorText_.empty() ? (switchY - 18.0f * scale_) : (errorBounds_.y() - 12.0f * scale_);
            const float midH = std::max(120.0f * scale_, midBot - midTop);

            nowPanel_.setBounds(padX, midTop, sideW, midH);

            const float soundH = standalone_ ? 98.0f * scale_ : 74.0f * scale_;
            const float browserH = std::max(80.0f * scale_, midH - soundH - 12.0f * scale_);
            const float rightX = w - padX - sideW;
            beatBrowser_.setBounds(rightX, midTop, sideW, browserH);
            soundOrSync_.setBounds(rightX, midTop + browserH + 12.0f * scale_, sideW, soundH);

            const float dialX = padX + sideW + colGap;
            const float dialW = std::max(120.0f * scale_, rightX - colGap - dialX);
            dial_.setBounds(dialX, midTop, dialW, midH);

            switchBar_.setBounds(padX, switchY, w - 2.0f * padX, switchH);
            overlay_.setBounds(0.0f, 0.0f, w, h);
            dropOverlay_.setBounds(0.0f, 0.0f, w, h);
        }

        void timerCallback() override
        {
            overlay_.flushRetired();
            if (fileDialog_) {
                const std::weak_ptr<bool> alive = alive_;
                const bool open = fileDialog_->update();
                if (alive.expired())
                    return;

                if (!open) {
                    if (fileDialog_->unavailable()) {
                        uiError_ = "No file dialog available (install xdg-desktop-portal, zenity, or kdialog, or drag and drop a file).";
                        updateErrorBanner();
                    }
                    fileDialog_.reset();
                }
            }
            if (onTimer)
                onTimer();

            refresh();
        }

        void refresh()
        {
            const double now = nowSeconds();
            const auto info = host_.beatInfo();
            const auto status = host_.beatStatus();
            const auto pb = host_.playbackState();
            const bool tempoSynced = host_.paramValue(plugin::ParamId::TempoSync) >= 0.5f;

            // Update beat metadata when changed
            const bool beatChanged = (info != beatInfo_) || (status.hasPending != beatStatus_.hasPending)
                || (status.pendingIdOrPath != beatStatus_.pendingIdOrPath)
                || (status.idOrPath != beatStatus_.idOrPath)
                || (status.failed != beatStatus_.failed)
                || (status.error != beatStatus_.error);

            if (beatChanged) {
                beatInfo_ = info;
                beatStatus_ = status;
                if (beatInfo_)
                    dial_.setBeat(*beatInfo_);

                nowPanel_.setBeat(beatInfo_, beatStatus_);
                beatError_ = status.failed ? status.error : std::string();
                if (!status.failed)
                    uiError_.clear();

                updateErrorBanner();
            }

            const Settings feel = plugin::feelOf(host_.paramValue(plugin::ParamId::Busyness),
                host_.paramValue(plugin::ParamId::Intensity), host_.paramValue(plugin::ParamId::Tightness));
            nowPanel_.setFeel(host_, now);
            dial_.setFeel(feel, now);
            const bool playing = (pb.status != plugin::Status::Stopped);
            dial_.setState(pb, now);

            // Drain live hits for dial
            plugin::HitEvent hits[64];
            const size_t nHits = host_.drainHits(hits, 64);
            for (size_t i = 0; i < nHits; ++i)
                dial_.addHit(hits[i], now);

            int numFills = 0;
            if (beatInfo_ && pb.partIndex >= 0 && pb.partIndex < static_cast<int>(beatInfo_->parts.size()))
                numFills = beatInfo_->parts[static_cast<size_t>(pb.partIndex)].numFills;

            std::string sub = fillCounterText(pb.status, pb.fillIndex, numFills);
            if (sub.empty() && standalone_ && standalone_->kitLoading() && !playing)
                sub = "Loading kit\u2026";

            const bool mainHeld = mainPressed_ || pb.mainHeld;
            dial_.setCenterText(webStatusLabel(pb.status), sub);
            dial_.setHint(mainHeld ? "" : nowPanel_.hint(pb.status));
            dial_.tick(now);

            const std::vector<plugin::PartInfo> emptyParts;
            const auto& parts = beatInfo_ ? beatInfo_->parts : emptyParts;
            const double progress = mainHoldProgress(mainPressed_, now - mainDownTime_, static_cast<int>(parts.size()), pb);
            const auto mainView = computeMainSwitchView(pb.status, pb.partIndex, parts, mainHeld, progress);

            nowPanel_.setPlayback(pb, mainView.comingPartIndex, tempoSynced, mainView.holdTier);
            beatBrowser_.setStatus(beatStatus_, playing);
            soundOrSync_.refresh();
            switchBar_.updateState(pb.status, pb.partIndex, parts,
                beatInfo_ && beatInfo_->hasBreak, mainHeld, accentPressed_, breakPressed_, progress);

            if (overlay_.isOpen())
                overlay_.refreshDialog();

            if (standalone_) {
                const size_t act = standalone_->midiActivityCount();
                if (act != lastMidiActivity_) {
                    lastMidiActivity_ = act;
                    midiFlashUntil_ = now + 0.3;
                }
                const bool flash = (now < midiFlashUntil_);
                header_.setMidiInfo(standalone_->midiConnected(), standalone_->currentMidiDeviceName(), flash);
            }

            lastPlayback_ = pb;
        }

        plugin::EditorHost& host_;
        EditorState& state_;
        StandaloneSettings* standalone_ = nullptr;
        float scale_ = 1.0f;

        HeaderBar header_;
        NowPanel nowPanel_;
        DialFrame dial_;
        BeatBrowser beatBrowser_;
        SoundOrSyncPanel soundOrSync_;
        SwitchBar switchBar_;
        ModalOverlay overlay_;
        DropOverlay dropOverlay_;

        std::shared_ptr<const plugin::BeatInfo> beatInfo_;
        plugin::BeatStatus beatStatus_;
        plugin::PlaybackState lastPlayback_;
        TapTempo tapTempo_;
        std::string beatError_;
        std::string uiError_;
        std::string errorText_;
        visage::Bounds errorBounds_;

        bool mainPressed_ = false;
        double mainDownTime_ = 0.0;
        bool accentPressed_ = false;
        bool breakPressed_ = false;

        size_t lastMidiActivity_ = 0;
        double midiFlashUntil_ = 0.0;

        std::unique_ptr<platform::FileDialog> fileDialog_;
        std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    };

} // namespace

struct Editor::Impl {
    Impl(plugin::EditorHost& host, EditorState& state, StandaloneSettings* standalone)
        : state(state)
        , root(host, state, standalone)
    {
    }

    float zoom() const noexcept { return static_cast<float>(state.zoom > 0 ? state.zoom : 100) / 100.0f; }

    void setSize(float width, float height)
    {
        window.setMinimumDimensions(kMinWidth * zoom(), kMinHeight * zoom());
        window.setWindowDimensions(visage::Dimension::logicalPixels(width), visage::Dimension::logicalPixels(height));
    }

    bool setZoom(int percent)
    {
        const int prevZoom = std::exchange(state.zoom, percent);
        const float prevW = window.width();
        const float prevH = window.height();
        refused = false;
        setSize(kDefaultWidth * zoom(), kDefaultHeight * zoom());
        if (!refused)
            return true;

        state.zoom = prevZoom;
        setSize(prevW, prevH);
        return false;
    }

    EditorState& state;
    visage::ApplicationWindow window;
    Root root;
    bool sizedByHost = false;
    bool refused = false;
};

bool Editor::supported()
{
#ifdef __linux__
    visage::Renderer& renderer = visage::Renderer::instance();
    if (!renderer.initialized())
        renderer.initializeWindowless();

    return renderer.supported();
#else
    return true;
#endif
}

Editor::Editor(plugin::EditorHost& host, EditorState& state, StandaloneSettings* standalone)
    : impl_(std::make_unique<Impl>(host, state, standalone))
{
    visage::ApplicationWindow& window = impl_->window;
    window.addChild(impl_->root);
    window.onResize() += [this] {
        impl_->root.setBounds(0, 0, impl_->window.width(), impl_->window.height());
    };
    impl_->setZoom(state.zoom > 0 ? state.zoom : platform::defaultUiZoom());
    window.onWindowContentsResized() += [this] {
        impl_->sizedByHost = false;
        impl_->refused = onResizeRequest && !onResizeRequest() && !impl_->sizedByHost;
    };
    impl_->root.onZoom = [this](int z) { return impl_->setZoom(z); };
    impl_->root.onTimer = [this] {
        if (onTimer)
            onTimer();
    };
    impl_->root.nativeWindow = [this] { return nativeWindow(); };
}

Editor::~Editor()
{
    impl_->window.close();
}

bool Editor::attach(void* parent)
{
    impl_->window.show(parent);
    if (impl_->window.window() != nullptr) {
        impl_->root.requestKeyboardFocus();
        return true;
    }
    return false;
}

void Editor::show()
{
    if (impl_->window.window()) {
        impl_->window.window()->show();
        impl_->root.requestKeyboardFocus();
    }
}

void Editor::hide()
{
    if (impl_->window.window())
        impl_->window.window()->hide();
}

bool Editor::open(const std::string& title)
{
    impl_->window.setTitle(title);
    impl_->window.show();
    if (impl_->window.window() != nullptr) {
        impl_->root.requestKeyboardFocus();
        return true;
    }
    return false;
}

void Editor::run()
{
    impl_->window.runEventLoop();
}

void Editor::setSize(uint32_t width, uint32_t height)
{
    impl_->sizedByHost = true;
#ifdef __APPLE__
    impl_->window.setWindowDimensionsFromHost(static_cast<int>(width), static_cast<int>(height));
#else
    impl_->window.setNativeWindowDimensionsFromHost(static_cast<int>(width), static_cast<int>(height));
#endif
}

void Editor::adjustSize(uint32_t& width, uint32_t& height) const
{
#ifdef __APPLE__
    width = std::max(width, static_cast<uint32_t>(std::lround(kMinWidth * impl_->zoom())));
    height = std::max(height, static_cast<uint32_t>(std::lround(kMinHeight * impl_->zoom())));
#else
    impl_->window.adjustWindowDimensions(&width, &height, true, true);
#endif
}

uint32_t Editor::width() const
{
#ifdef __APPLE__
    return static_cast<uint32_t>(std::lround(impl_->window.width()));
#else
    return static_cast<uint32_t>(impl_->window.nativeWidth());
#endif
}

uint32_t Editor::height() const
{
#ifdef __APPLE__
    return static_cast<uint32_t>(std::lround(impl_->window.height()));
#else
    return static_cast<uint32_t>(impl_->window.nativeHeight());
#endif
}

void* Editor::nativeWindow() const
{
    return impl_->window.window() ? impl_->window.window()->nativeHandle() : nullptr;
}

int Editor::fileDescriptor() const
{
    return impl_->window.window() ? impl_->window.window()->posixFd() : -1;
}

void Editor::processEvents()
{
    if (impl_->window.window())
        impl_->window.window()->processPluginFdEvents();
}

} // namespace batteur::ui
