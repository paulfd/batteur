#include "Engine.h"
#include "KitFiles.h"
#include "BundledBeats.h"
#include "Core.h"
#include "DialModel.h"
#include "GestureLogic.h"
#include "Theme.h"
#include <chrono>
#include <sfizz.h>
#include <utility>
#include <vector>

using namespace batteur::plugin;

namespace {
// One writer and one reader, even when the audio route changes.
struct Queue {
    BTNote notes[256] {};
    std::atomic<unsigned> read { 0 }, write { 0 };
    bool push(BTNote note)
    {
        const unsigned w = write.load(std::memory_order_relaxed);
        if (w - read.load(std::memory_order_acquire) >= 256)
            return false;

        notes[w % 256] = note;
        write.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(BTNote& note)
    {
        const unsigned r = read.load(std::memory_order_relaxed);
        if (r == write.load(std::memory_order_acquire))
            return false;

        note = notes[r % 256];
        read.store(r + 1, std::memory_order_release);
        return true;
    }
};
constexpr int block = 256;
void release(sfizz_synth_t* s)
{
    if (s)
        sfizz_free(s);
}
}

struct BTPlayer final : Host {
    Core core { *this };
    Queue input, output;
    std::atomic<bool> overflow { false };
    std::atomic<float> tempo { -1 };
    std::atomic<sfizz_synth_t*> ready { nullptr }, retired { nullptr };
    sfizz_synth_t* kit = nullptr;
    std::shared_ptr<const BeatInfo> info;
    BeatStatus status;
    batteur::ui::MainSwitchView switchView;
    batteur::ui::DialModel dial;
    std::vector<batteur::ui::DialDot> dots;
    int frames = block;

    ~BTPlayer() override
    {
        release(kit);
        release(ready.load());
        release(retired.load());
    }
    // Loads use Core::loadBeat directly. btPoll services retirement.
    bool scheduleWork(const void*, uint32_t) override { return false; }
    void log(LogLevel, const char*) override {}
    void play(int delay, uint8_t key, float velocity)
    {
        if (!kit)
            return;

        delay = std::clamp(delay, 0, frames - 1);
        if (velocity > 0)
            sfizz_send_hd_note_on(kit, delay, key, velocity);
        else
            sfizz_send_hd_note_off(kit, delay, key, 0);
    }
    void emitNote(int delay, uint8_t, uint8_t key, float velocity) override
    {
        play(delay, key, velocity);
        output.push({ key, static_cast<uint8_t>(std::clamp(std::lround(velocity * 127), 0L, 127L)) });
    }
};

BTPlayer* btCreate()
{
    auto player = std::make_unique<BTPlayer>();
    player->core.setSampleRate(48000);
    if (!player->core.loadBeat(BeatOrigin::Bundled, kDefaultBeatId, SwapMode::Immediate, true) || !player->core.applyPendingReadyBeatInactive())
        return nullptr;

    return player.release();
}
void btDestroy(BTPlayer* p) { delete p; }
int btCount() { return int(bundledBeats().size()); }
BTBeat btBeat(int index)
{
    const auto& b = bundledBeats().at(index);
    return { b.id, b.name, b.family, int(std::round(b.bpm)), b.timeNum, b.timeDenom };
}
template <class Load>
static bool publishKit(BTPlayer* p, Load load)
{
    auto* s = sfizz_create_synth();
    if (!s)
        return false;

    sfizz_set_sample_rate(s, 48000);
    sfizz_set_samples_per_block(s, block);
    if (!load(s)) {
        release(s);

        return false;
    }
    release(p->ready.exchange(s));
    return true;
}
bool btKit(BTPlayer* p, const char* path)
{
    return publishKit(p, [&](auto* s) { return sfizz_load_file(s, path); });
}
bool btImportedKit(BTPlayer* p, const char* root, const char* sfz, BTCopyKitFile copy, void* context)
{
    return publishKit(p, [&](auto* s) { return KitFiles::load(s, root, sfz, copy, context); });
}
bool btLoad(BTPlayer* p, const char* id, bool file)
{
    return p->core.loadBeat(file ? BeatOrigin::File : BeatOrigin::Bundled, id, SwapMode::NextBarLine, true);
}
void btCancel(BTPlayer* p) { p->core.cancelPendingBeat(); }
void btTempo(BTPlayer* p, float bpm) { p->tempo.store(bpm); }
void btFeel(BTPlayer* p, float busyness, float intensity, float tightness)
{
    // The core only stores these, atomically
    p->core.setParam(ParamId::Busyness, busyness);
    p->core.setParam(ParamId::Intensity, intensity);
    p->core.setParam(ParamId::Tightness, tightness);
}
void btNote(BTPlayer* p, uint8_t key, uint8_t velocity)
{
    if (key < 128 && velocity < 128 && !p->input.push({ key, velocity }))
        p->overflow.store(true);
}
bool btOutput(BTPlayer* p, BTNote* note) { return p->output.pop(*note); }

void btRender(BTPlayer* p, float* left, float* right, int frames)
{
    while (frames > 0) {
        const int n = p->frames = std::min(block, frames);
        if (!p->retired.load()) {
            if (auto* next = p->ready.exchange(nullptr)) {
                p->retired.store(p->kit);

                p->kit = next;
            }
        }
        const float bpm = p->tempo.exchange(-1);
        if (bpm == 0)
            p->core.resetTempoToBeat();
        else if (bpm > 0)
            p->core.setParam(ParamId::Tempo, bpm);

        BTNote note;
        for (int i = 0; i < 256 && p->input.pop(note); ++i) {
            const float v = note.velocity / 127.f;
            if (!p->core.handleMidiNote(v > 0, 0, note.key, v))
                p->play(0, note.key, v);
        }
        if (p->overflow.exchange(false))
            p->core.reset();

        p->core.process(n);
        if (p->kit) {
            float* channels[] = { left, right };

            sfizz_render_block(p->kit, channels, 2, n);
        } else {
            std::fill_n(left, n, 0.f);
            std::fill_n(right, n, 0.f);
        }
        left += n;
        right += n;
        frames -= n;
    }
}

// Run Batteur's UI logic on the polling thread. Keep its strings alive until
// the next snapshot, and use the exact progress the core uses on release.
static BTSwitchFeedback switchFeedback(BTPlayer* p, const PlaybackState& s, int part)
{
    using namespace batteur::ui;
    const auto& parts = p->info->parts;
    // Show the first sweep from touch-down without changing the audio-frame
    // thresholds for a fill, a part change or cancellation.
    p->switchView = computeMainSwitchView(s.status, part, parts, s.mainHeld, s.mainHoldProgress, 0.0);
    const auto& view = p->switchView;
    const bool showRelease = view.moves || view.cancels;
    const int next = view.holdTier + 1;
    return {
        s.mainHeld, view.canMove, view.comingPartIndex, view.holdSweep,
        view.cancels ? theme::kMainPressed : theme::holdTierColor(view.holdTier),
        next >= int(parts.size()) ? theme::kMainPressed : theme::holdTierColor(next),
        showRelease ? view.label.c_str() : nullptr,
        showRelease ? view.hint.c_str() : nullptr,
        view.showHoldLegend ? (view.multiPartPick ? "Pick part" : "Next part") : nullptr
    };
}

static void updateDial(BTPlayer* p, const PlaybackState& state, bool beatChanged)
{
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (beatChanged)
        p->dial.setBeat(p->info->timeNum, p->info->timeDenom, p->info->bpm, p->info->loops);

    p->dial.setFeel(feelOf(p->core.paramValue(ParamId::Busyness), p->core.paramValue(ParamId::Intensity),
                        p->core.paramValue(ParamId::Tightness)),
        now);
    p->dial.setState(state, now);
    HitEvent hit;
    while (p->core.drainHits(&hit, 1) > 0)
        p->dial.addHit(hit, now);

    p->dial.pruneAndStep(now);
    p->dots = p->dial.dots(now);
}

BTSnapshot btPoll(BTPlayer* p)
{
    p->core.flushRetired();
    release(p->retired.exchange(nullptr));
    const auto previous = std::exchange(p->info, p->core.beatInfo());
    p->status = p->core.beatStatus();
    const auto& b = *p->info;
    const auto s = p->core.playbackState();
    const int part = std::clamp(s.partIndex, 0, int(b.parts.size()) - 1);
    updateDial(p, s, p->info != previous);
    return { int(s.status), part, s.fillIndex, int(b.parts.size()), b.parts[part].numFills,
        b.timeNum, b.timeDenom, s.effectiveTempo, s.barPosition / std::max(1, b.timeNum),
        switchFeedback(p, s, part), b.hasBreak, s.tempoCustomized, b.idOrPath.c_str(), b.name.c_str(),
        p->status.hasPending ? p->status.pendingIdOrPath.c_str() : "",
        b.author.c_str(), b.license.c_str() };
}
const char* btPart(BTPlayer* p, int i) { return p->info->parts.at(i).name.c_str(); }
bool btDot(BTPlayer* p, int i, BTDot* dot)
{
    if (size_t(i) >= p->dots.size())
        return false;

    const auto& d = p->dots[i];
    const float beats = static_cast<float>(p->dial.beats());
    *dot = { d.position / beats, batteur::ui::hitRadius(d.velocity, 0), d.opacity, d.flash,
        d.reachStart / beats, d.reachEnd / beats, batteur::ui::ringIndexForNote(d.note), d.hollow };
    return true;
}
