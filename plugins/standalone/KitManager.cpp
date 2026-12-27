#include "KitManager.h"
#include "../platform/Filesystem.h"
#include <algorithm>
#include <cmath>
#include <filesystem>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif

namespace batteur::standalone {

namespace fs = std::filesystem;

namespace {

    struct BundledKitSpec {
        const char* id;
        const char* name;
        const char* sfzFile;
    };

    constexpr BundledKitSpec kBundledKits[] = {
        { "Tiny_Black_Pearl", "Tiny Black Pearl", "Tiny_Black_Pearl_Balanced.sfz" },
        { "Tiny_Red_Zeppelin", "Tiny Red Zeppelin", "Tiny_Red_Zeppelin_Balanced.sfz" },
        { "Tiny_Blonde_Bop", "Tiny Blonde Bop", "Tiny_Blonde_Bop_Balanced.sfz" },
        { "Tiny_Buskman", "Tiny Buskman", "Tiny_Buskman_Balanced.sfz" },
    };

    fs::path executableDir()
    {
#if defined(_WIN32)
        wchar_t buf[MAX_PATH] {};
        const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
        return len > 0 ? fs::path(std::wstring(buf, len)).parent_path() : fs::path(".");
#elif defined(__APPLE__)
        uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);
        std::string buf(size, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) == 0)
            return fs::path(buf.c_str()).parent_path();

        return fs::path(".");
#else
        char buf[4096] {};
        const ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
        return len > 0 ? fs::path(std::string(buf, static_cast<size_t>(len))).parent_path() : fs::path(".");
#endif
    }

} // namespace

std::string KitManager::findKitsDir()
{
    const fs::path exeDir = executableDir();
    std::vector<fs::path> candidates = {
        exeDir / "kits",
        exeDir / ".." / "Resources" / "kits",
        exeDir / ".." / "share" / "batteur" / "kits",
    };
#ifdef BATTEUR_SOURCE_KITS_DIR
    candidates.emplace_back(BATTEUR_SOURCE_KITS_DIR);
#endif
    std::error_code ec;
    for (const auto& dir : candidates) {
        if (fs::is_directory(dir, ec) && fs::exists(dir / "Tiny_Black_Pearl_Balanced.sfz", ec))
            return platform::pathToUtf8(fs::weakly_canonical(dir, ec));
    }
    return {};
}

KitManager::KitManager()
    : kitsDir_(findKitsDir())
{
    for (const auto& spec : kBundledKits)
        kits_.push_back({ spec.id, spec.name });

    worker_ = std::thread([this] { workerLoop(); });
}

KitManager::~KitManager()
{
    {
        std::lock_guard<std::mutex> lock(reqMutex_);
        stopWorker_ = true;
        reqCv_.notify_all();
    }
    if (worker_.joinable())
        worker_.join();

    flushRetired();
    delete ready_.exchange(nullptr, std::memory_order_acq_rel);
    delete previous_;
    previous_ = nullptr;
    delete active_;
    active_ = nullptr;
}

std::string KitManager::kitPathForId(const std::string& id) const
{
    if (kitsDir_.empty())
        return {};

    for (const auto& spec : kBundledKits) {
        if (id == spec.id)
            return platform::pathToUtf8(platform::utf8ToPath(kitsDir_) / spec.sfzFile);
    }
    return {};
}

std::string KitManager::kitIdForPath(const std::string& path) const
{
    if (path.empty())
        return {};

    const fs::path target = platform::utf8ToPath(path).filename();
    for (const auto& spec : kBundledKits) {
        if (target == spec.sfzFile)
            return spec.id;
    }
    return {};
}

void KitManager::prepare(double sampleRate)
{
    if (sampleRate > 0.0 && std::isfinite(sampleRate))
        sampleRate_.store(sampleRate, std::memory_order_relaxed);

    if (active_ && active_->synth) {
        active_->synth->setSampleRate(static_cast<float>(sampleRate_.load(std::memory_order_relaxed)));
        active_->synth->setSamplesPerBlock(kMaxBlockFrames);
    }
    if (previous_ && previous_->synth) {
        previous_->synth->setSampleRate(static_cast<float>(sampleRate_.load(std::memory_order_relaxed)));
        previous_->synth->setSamplesPerBlock(kMaxBlockFrames);
    }
}

void KitManager::requestKit(const std::string& kitId)
{
    const std::string path = kitPathForId(kitId);
    if (path.empty()) {
        std::lock_guard<std::mutex> lock(metaMutex_);
        lastError_ = "Drum kit files not found for " + kitId;
        return;
    }
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        currentKitId_ = kitId;
        currentPath_ = path;
        lastError_.clear();
    }
    loading_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(reqMutex_);
        pendingReq_ = { path, kitId, sampleRate_.load(std::memory_order_relaxed), true };
        reqCv_.notify_one();
    }
}

void KitManager::requestSfzFile(const std::string& path)
{
    if (path.empty())
        return;

    const std::string matchedId = kitIdForPath(path);
    {
        std::lock_guard<std::mutex> lock(metaMutex_);
        currentKitId_ = matchedId;
        currentPath_ = path;
        lastError_.clear();
    }
    loading_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(reqMutex_);
        pendingReq_ = { path, matchedId, sampleRate_.load(std::memory_order_relaxed), true };
        reqCv_.notify_one();
    }
}

void KitManager::waitForLoad()
{
    while (loading_.load(std::memory_order_acquire))
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
}

std::string KitManager::currentKitId() const
{
    std::lock_guard<std::mutex> lock(metaMutex_);
    return currentKitId_;
}

std::string KitManager::sfzPath() const
{
    std::lock_guard<std::mutex> lock(metaMutex_);
    return currentPath_;
}

std::string KitManager::lastError() const
{
    std::lock_guard<std::mutex> lock(metaMutex_);
    return lastError_;
}

void KitManager::setVolume(float gain) noexcept
{
    targetVolume_.store(std::clamp(gain, 0.0f, 1.0f), std::memory_order_relaxed);
}

void KitManager::workerLoop()
{
    while (true) {
        LoadReq req;
        {
            std::unique_lock<std::mutex> lock(reqMutex_);
            reqCv_.wait(lock, [this] { return stopWorker_ || pendingReq_.valid; });
            if (stopWorker_)
                break;

            req = std::move(pendingReq_);
            pendingReq_ = {};
        }

        flushRetired();

        auto slot = std::make_unique<SynthSlot>();
        slot->path = req.path;
        slot->kitId = req.kitId;
        slot->synth = std::make_unique<sfz::Sfizz>();
        slot->synth->setSampleRate(static_cast<float>(req.sampleRate));
        slot->synth->setSamplesPerBlock(kMaxBlockFrames);

        const bool ok = slot->synth->loadSfzFile(req.path);
        if (!ok) {
            std::lock_guard<std::mutex> lock(metaMutex_);
            lastError_ = "Could not load " + platform::pathToUtf8(platform::utf8ToPath(req.path).filename());
        } else {
            SynthSlot* old = ready_.exchange(slot.release(), std::memory_order_acq_rel);
            delete old;
            std::lock_guard<std::mutex> lock(metaMutex_);
            lastError_.clear();
        }

        bool more = false;
        {
            std::lock_guard<std::mutex> lock(reqMutex_);
            more = pendingReq_.valid;
        }
        if (!more)
            loading_.store(false, std::memory_order_release);
    }
}

void KitManager::retireSlot(SynthSlot* slot) noexcept
{
    if (!slot)
        return;

    const size_t w = retireWrite_.load(std::memory_order_relaxed);
    const size_t r = retireRead_.load(std::memory_order_acquire);
    if (w - r >= kRetiredCap)
        return;

    retired_[w % kRetiredCap] = slot;
    retireWrite_.store(w + 1, std::memory_order_release);
}

void KitManager::applyPendingSwap() noexcept
{
    if (!ready_.load(std::memory_order_acquire))
        return;

    const size_t w = retireWrite_.load(std::memory_order_relaxed);
    const size_t r = retireRead_.load(std::memory_order_acquire);
    if (previous_ && (w - r >= kRetiredCap))
        return;

    SynthSlot* incoming = ready_.exchange(nullptr, std::memory_order_acq_rel);
    if (!incoming)
        return;

    if (incoming->synth) {
        incoming->synth->setSampleRate(static_cast<float>(sampleRate_.load(std::memory_order_relaxed)));
        incoming->synth->setSamplesPerBlock(kMaxBlockFrames);
    }
    if (previous_) {
        retireSlot(previous_);
        previous_ = nullptr;
    }
    previous_ = active_;
    active_ = incoming;
}

void KitManager::flushRetired()
{
    std::lock_guard<std::mutex> lock(retireMutex_);
    size_t r = retireRead_.load(std::memory_order_relaxed);
    const size_t w = retireWrite_.load(std::memory_order_acquire);
    while (r != w) {
        SynthSlot* slot = retired_[r % kRetiredCap];
        retired_[r % kRetiredCap] = nullptr;
        ++r;
        retireRead_.store(r, std::memory_order_release);
        delete slot;
    }
}

void KitManager::noteOn(int delay, uint8_t key, float velocity) noexcept
{
    if (active_ && active_->synth)
        active_->synth->hdNoteOn(delay, key, velocity);
}

void KitManager::noteOff(int delay, uint8_t key) noexcept
{
    if (active_ && active_->synth)
        active_->synth->hdNoteOff(delay, key, 0.0f);
}

void KitManager::renderBlock(float* left, float* right, int frames) noexcept
{
    applyPendingSwap();

    const bool silence = silenceRequested_.exchange(false, std::memory_order_acq_rel);
    if (active_ && active_->synth) {
        float* bufs[2] = { left, right };
        active_->synth->renderBlock(bufs, static_cast<size_t>(frames), 1);
    } else {
        std::fill_n(left, frames, 0.0f);
        std::fill_n(right, frames, 0.0f);
    }

    if (previous_ && previous_->synth) {
        float* tailBufs[2] = { tailL_.data(), tailR_.data() };
        previous_->synth->renderBlock(tailBufs, static_cast<size_t>(frames), 1);
        for (int i = 0; i < frames; ++i) {
            left[i] += tailL_[static_cast<size_t>(i)];
            right[i] += tailR_[static_cast<size_t>(i)];
        }
        if (previous_->synth->getNumActiveVoices() == 0) {
            const size_t w = retireWrite_.load(std::memory_order_relaxed);
            const size_t r = retireRead_.load(std::memory_order_acquire);
            if (w - r < kRetiredCap) {
                retireSlot(previous_);
                previous_ = nullptr;
            }
        }
    }

    if (silence) {
        for (int i = 0; i < frames; ++i) {
            const float fade = 1.0f - static_cast<float>(i + 1) / static_cast<float>(frames);
            left[i] *= fade;
            right[i] *= fade;
        }
        if (active_ && active_->synth)
            active_->synth->allSoundOff();

        if (previous_ && previous_->synth)
            previous_->synth->allSoundOff();
    } else {
        const float target = targetVolume_.load(std::memory_order_relaxed);
        const float step = (target - currentVolume_) / static_cast<float>(std::max(1, frames));
        for (int i = 0; i < frames; ++i) {
            currentVolume_ += step;
            left[i] *= currentVolume_;
            right[i] *= currentVolume_;
        }
        currentVolume_ = target;
    }
}

} // namespace batteur::standalone
