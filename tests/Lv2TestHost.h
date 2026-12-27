// Minimal cross-platform in-process LV2 test host.
#pragma once

#include "Ports.h"
#include <ardour/lv2_extensions.h>
#include <lv2/atom/forge.h>
#include <lv2/atom/util.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/core/lv2.h>
#include <lv2/log/log.h>
#include <lv2/midi/midi.h>
#include <lv2/options/options.h>
#include <lv2/parameters/parameters.h>
#include <lv2/patch/patch.h>
#include <lv2/state/state.h>
#include <lv2/time/time.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>
#include <mod-hmi.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lv2test {

class UridMap {
public:
    UridMap()
    {
        map_ = { this, [](LV2_URID_Map_Handle h, const char* uri) {
                    return static_cast<UridMap*>(h)->map(uri);
                } };
        unmap_ = { this, [](LV2_URID_Unmap_Handle h, LV2_URID urid) {
                      return static_cast<UridMap*>(h)->unmap(urid);
                  } };
    }

    LV2_URID map(const char* uri)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = ids_.find(uri);
        if (it != ids_.end())
            return it->second;

        uris_.emplace_back(uri);
        const auto id = static_cast<LV2_URID>(uris_.size());
        ids_.emplace(uri, id);
        return id;
    }

    const char* unmap(LV2_URID urid)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return (urid == 0 || urid > uris_.size()) ? nullptr : uris_[urid - 1].c_str();
    }

    LV2_URID_Map* mapFeature() { return &map_; }
    LV2_URID_Unmap* unmapFeature() { return &unmap_; }

private:
    std::mutex mutex_;
    std::deque<std::string> uris_;
    std::map<std::string, LV2_URID> ids_;
    LV2_URID_Map map_ {};
    LV2_URID_Unmap unmap_ {};
};

class Worker {
public:
    explicit Worker(bool threaded = false)
        : threaded_(threaded)
    {
        schedule_ = { this, &Worker::schedule };
    }

    ~Worker() { stop(); }

    void start(const LV2_Worker_Interface* iface, LV2_Handle handle)
    {
        iface_ = iface;
        handle_ = handle;
        if (threaded_)
            thread_ = std::thread([this] { loop(); });
    }

    void stop()
    {
        if (!threaded_)
            return;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable())
            thread_.join();
    }

    void drainSync()
    {
        std::deque<std::vector<uint8_t>> batch;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            batch.swap(queue_);
        }
        for (const auto& msg : batch)
            processOne(msg);
    }

    void waitIdle()
    {
        if (!threaded_) {
            drainSync();
            return;
        }

        while (true) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (queue_.empty() && !busy_)
                    return;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    }

    LV2_Worker_Schedule* scheduleFeature() { return &schedule_; }
    int scheduleCount() const { return scheduleCount_.load(std::memory_order_acquire); }

private:
    static LV2_Worker_Status schedule(LV2_Worker_Schedule_Handle handle, uint32_t size, const void* data)
    {
        auto* self = static_cast<Worker*>(handle);
        if (!data || size == 0)
            return LV2_WORKER_ERR_UNKNOWN;

        self->scheduleCount_.fetch_add(1, std::memory_order_release);
        const auto* bytes = static_cast<const uint8_t*>(data);
        {
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->queue_.emplace_back(bytes, bytes + size);
        }
        self->cv_.notify_one();
        return LV2_WORKER_SUCCESS;
    }

    static LV2_Worker_Status respond(LV2_Worker_Respond_Handle, uint32_t, const void*)
    {
        return LV2_WORKER_SUCCESS;
    }

    void processOne(const std::vector<uint8_t>& msg)
    {
        if (iface_ && iface_->work)
            iface_->work(handle_, &Worker::respond, this, static_cast<uint32_t>(msg.size()), msg.data());
    }

    void loop()
    {
        while (true) {
            std::vector<uint8_t> msg;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
                if (stopping_ && queue_.empty())
                    return;

                msg = std::move(queue_.front());
                queue_.pop_front();
                busy_ = true;
            }
            processOne(msg);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                busy_ = false;
            }
        }
    }

    bool threaded_;
    const LV2_Worker_Interface* iface_ = nullptr;
    LV2_Handle handle_ = nullptr;
    LV2_Worker_Schedule schedule_ {};
    std::atomic<int> scheduleCount_ { 0 };
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::vector<uint8_t>> queue_;
    bool busy_ = false;
    bool stopping_ = false;
    std::thread thread_;
};

class Module {
public:
    explicit Module(const std::string& path)
    {
#if defined(_WIN32)
        lib_ = LoadLibraryA(path.c_str());
        if (lib_)
            fn_ = reinterpret_cast<Lv2DescriptorFn>(GetProcAddress(lib_, "lv2_descriptor"));
#else
        lib_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (lib_)
            fn_ = reinterpret_cast<Lv2DescriptorFn>(dlsym(lib_, "lv2_descriptor"));
#endif
    }

    ~Module()
    {
        if (lib_) {
#if defined(_WIN32)
            FreeLibrary(lib_);
#else
            dlclose(lib_);
#endif
        }
    }

    bool valid() const { return fn_ != nullptr; }
    const LV2_Descriptor* descriptor(uint32_t index = 0) const { return fn_ ? fn_(index) : nullptr; }

private:
    using Lv2DescriptorFn = const LV2_Descriptor* (*)(uint32_t);
#if defined(_WIN32)
    HMODULE lib_ = nullptr;
#else
    void* lib_ = nullptr;
#endif
    Lv2DescriptorFn fn_ = nullptr;
};

struct StateStore {
    std::mutex mutex;
    struct Entry {
        std::vector<uint8_t> data;
        uint32_t type = 0;
        uint32_t flags = 0;
    };
    std::map<uint32_t, Entry> entries;
};

class Instance {
public:
    Instance(const LV2_Descriptor* desc, double sampleRate, const std::string& bundlePath,
        bool provideBoundedBlockLength = true, bool threadedWorker = false)
        : desc_(desc)
        , worker_(threadedWorker)
        , inBuf_(65536, 0)
        , outBuf_(65536, 0)
        , controls_(batteur::lv2::PORT_COUNT, 0.0f)
    {
        controls_[batteur::lv2::PORT_ACCENT_NOTE] = 49.0f;
        controls_[batteur::lv2::PORT_TEMPO] = 120.0f;
        controls_[batteur::lv2::PORT_MIDI_TRIGGERS] = 1.0f;
        controls_[batteur::lv2::PORT_MIDI_PASSTHROUGH] = 1.0f;

        sampleRateOpt_ = static_cast<float>(sampleRate);
        maxBlockOpt_ = 512;
        options_[0] = { LV2_OPTIONS_INSTANCE, 0, urids_.map(LV2_PARAMETERS__sampleRate), sizeof(float), urids_.map(LV2_ATOM__Float), &sampleRateOpt_ };
        options_[1] = { LV2_OPTIONS_INSTANCE, 0, urids_.map(LV2_BUF_SIZE__maxBlockLength), sizeof(int32_t), urids_.map(LV2_ATOM__Int), &maxBlockOpt_ };
        options_[2] = { LV2_OPTIONS_INSTANCE, 0, 0, 0, 0, nullptr };

        midnamFeature_ = { this, [](LV2_Midnam_Handle h) {
                              static_cast<Instance*>(h)->midnamUpdates.fetch_add(1);
                          } };
        displayFeature_ = { this, [](LV2_Inline_Display_Handle h) {
                               static_cast<Instance*>(h)->displayDraws.fetch_add(1);
                           } };
        hmiFeature_.handle = this;
        hmiFeature_.size = sizeof(MOD_HMI_WidgetControl);
        hmiFeature_.set_led_with_blink = [](MOD_HMI_WidgetControl_Handle h, MOD_HMI_Addressing, MOD_HMI_LED_Colour c, int blink, int) {
            auto* self = static_cast<Instance*>(h);
            std::lock_guard<std::mutex> lock(self->hmiMutex);
            self->lastLedColour = c;
            self->lastLedBlink = blink;
        };
        hmiFeature_.set_value = [](MOD_HMI_WidgetControl_Handle h, MOD_HMI_Addressing, const char* v) {
            auto* self = static_cast<Instance*>(h);
            std::lock_guard<std::mutex> lock(self->hmiMutex);
            self->lastHmiValue = v ? v : "";
        };
        hmiFeature_.set_indicator = [](MOD_HMI_WidgetControl_Handle h, MOD_HMI_Addressing, float pos) {
            auto* self = static_cast<Instance*>(h);
            std::lock_guard<std::mutex> lock(self->hmiMutex);
            self->lastHmiIndicator = pos;
        };
        hmiFeature_.popup_message = [](MOD_HMI_WidgetControl_Handle h, MOD_HMI_Addressing, MOD_HMI_Popup_Style, const char*, const char* msg) {
            auto* self = static_cast<Instance*>(h);
            std::lock_guard<std::mutex> lock(self->hmiMutex);
            self->lastPopup = msg ? msg : "";
        };

        LV2_Feature mapFeat { LV2_URID__map, urids_.mapFeature() };
        LV2_Feature unmapFeat { LV2_URID__unmap, urids_.unmapFeature() };
        LV2_Feature workerFeat { LV2_WORKER__schedule, worker_.scheduleFeature() };
        LV2_Feature optsFeat { LV2_OPTIONS__options, options_.data() };
        LV2_Feature boundedFeat { LV2_BUF_SIZE__boundedBlockLength, nullptr };
        LV2_Feature midnamFeat { LV2_MIDNAM__update, &midnamFeature_ };
        LV2_Feature displayFeat { LV2_INLINEDISPLAY__queue_draw, &displayFeature_ };
        LV2_Feature hmiFeat { MOD_HMI__WidgetControl, &hmiFeature_ };

        std::vector<const LV2_Feature*> features;
        features.push_back(&mapFeat);
        features.push_back(&unmapFeat);
        features.push_back(&workerFeat);
        features.push_back(&optsFeat);
        if (provideBoundedBlockLength)
            features.push_back(&boundedFeat);

        features.push_back(&midnamFeat);
        features.push_back(&displayFeat);
        features.push_back(&hmiFeat);
        features.push_back(nullptr);

        handle_ = desc_->instantiate(desc_, sampleRate, bundlePath.c_str(), features.data());
        if (!handle_)
            return;

        workerIface_ = static_cast<const LV2_Worker_Interface*>(desc_->extension_data(LV2_WORKER__interface));
        stateIface_ = static_cast<const LV2_State_Interface*>(desc_->extension_data(LV2_STATE__interface));
        optionsIface_ = static_cast<const LV2_Options_Interface*>(desc_->extension_data(LV2_OPTIONS__interface));
        midnamIface_ = static_cast<const LV2_Midnam_Interface*>(desc_->extension_data(LV2_MIDNAM__interface));
        displayIface_ = static_cast<const LV2_Inline_Display_Interface*>(desc_->extension_data(LV2_INLINEDISPLAY__interface));
        hmiIface_ = static_cast<const MOD_HMI_PluginNotification*>(desc_->extension_data(MOD_HMI__PluginNotification));

        desc_->connect_port(handle_, batteur::lv2::PORT_IN, inBuf_.data());
        desc_->connect_port(handle_, batteur::lv2::PORT_OUT, outBuf_.data());
        for (uint32_t p = 2; p < batteur::lv2::PORT_COUNT; ++p)
            desc_->connect_port(handle_, p, &controls_[p]);

        worker_.start(workerIface_, handle_);
        if (desc_->activate)
            desc_->activate(handle_);

        lv2_atom_forge_init(&forge_, urids_.mapFeature());
        beginInput();
    }

    ~Instance()
    {
        worker_.stop();
        if (handle_) {
            if (desc_->deactivate)
                desc_->deactivate(handle_);

            desc_->cleanup(handle_);
        }
    }

    bool valid() const { return handle_ != nullptr; }
    LV2_Handle handle() const { return handle_; }
    UridMap& urids() { return urids_; }
    Worker& worker() { return worker_; }
    const LV2_State_Interface* stateIface() const { return stateIface_; }
    const LV2_Options_Interface* optionsIface() const { return optionsIface_; }
    const LV2_Midnam_Interface* midnamIface() const { return midnamIface_; }
    const LV2_Inline_Display_Interface* displayIface() const { return displayIface_; }
    const MOD_HMI_PluginNotification* hmiIface() const { return hmiIface_; }

    float& control(uint32_t port) { return controls_[port]; }

    void beginInput()
    {
        lv2_atom_forge_set_buffer(&forge_, inBuf_.data(), inBuf_.size());
        lv2_atom_forge_sequence_head(&forge_, &inFrame_, 0);
    }

    void sendPatchSetPath(const char* propUri, const std::string& path)
    {
        LV2_Atom_Forge_Frame frame;
        lv2_atom_forge_frame_time(&forge_, 0);
        lv2_atom_forge_object(&forge_, &frame, 0, urids_.map(LV2_PATCH__Set));
        lv2_atom_forge_key(&forge_, urids_.map(LV2_PATCH__property));
        lv2_atom_forge_urid(&forge_, urids_.map(propUri));
        lv2_atom_forge_key(&forge_, urids_.map(LV2_PATCH__value));
        lv2_atom_forge_path(&forge_, path.c_str(), static_cast<uint32_t>(path.size()));
        lv2_atom_forge_pop(&forge_, &frame);
    }

    void sendPatchGet(const char* propUri = nullptr)
    {
        LV2_Atom_Forge_Frame frame;
        lv2_atom_forge_frame_time(&forge_, 0);
        lv2_atom_forge_object(&forge_, &frame, 0, urids_.map(LV2_PATCH__Get));
        if (propUri) {
            lv2_atom_forge_key(&forge_, urids_.map(LV2_PATCH__property));
            lv2_atom_forge_urid(&forge_, urids_.map(propUri));
        }
        lv2_atom_forge_pop(&forge_, &frame);
    }

    void sendTimePosition(float bpm, float speed)
    {
        LV2_Atom_Forge_Frame frame;
        lv2_atom_forge_frame_time(&forge_, 0);
        lv2_atom_forge_object(&forge_, &frame, 0, urids_.map(LV2_TIME__Position));
        lv2_atom_forge_key(&forge_, urids_.map(LV2_TIME__beatsPerMinute));
        lv2_atom_forge_float(&forge_, bpm);
        lv2_atom_forge_key(&forge_, urids_.map(LV2_TIME__speed));
        lv2_atom_forge_float(&forge_, speed);
        lv2_atom_forge_pop(&forge_, &frame);
    }

    void sendMidi(int64_t frame, uint8_t b0, uint8_t b1, uint8_t b2)
    {
        const uint8_t msg[3] = { b0, b1, b2 };
        sendMidiRaw(frame, msg, 3);
    }

    void sendMidiRaw(int64_t frame, const uint8_t* msg, uint32_t size)
    {
        const LV2_Atom atom = { size, urids_.map(LV2_MIDI__MidiEvent) };
        lv2_atom_forge_frame_time(&forge_, frame);
        lv2_atom_forge_raw(&forge_, &atom, sizeof(atom));
        lv2_atom_forge_raw(&forge_, msg, size);
        lv2_atom_forge_pad(&forge_, sizeof(atom) + size);
    }

    void sendRawAtom(int64_t frame, const LV2_Atom* atom)
    {
        if (!atom)
            return;

        lv2_atom_forge_frame_time(&forge_, frame);
        lv2_atom_forge_raw(&forge_, atom, sizeof(LV2_Atom) + atom->size);
        lv2_atom_forge_pad(&forge_, sizeof(LV2_Atom) + atom->size);
    }

    void run(uint32_t frames)
    {
        lv2_atom_forge_pop(&forge_, &inFrame_);
        auto* outSeq = reinterpret_cast<LV2_Atom_Sequence*>(outBuf_.data());
        outSeq->atom.type = urids_.map(LV2_ATOM__Sequence);
        outSeq->atom.size = static_cast<uint32_t>(outBuf_.size());

        desc_->run(handle_, frames);
        beginInput();
    }

    const LV2_Atom_Sequence* outputSequence() const
    {
        return reinterpret_cast<const LV2_Atom_Sequence*>(outBuf_.data());
    }

    LV2_State_Status saveState(StateStore& store, bool withMapPath = true)
    {
        LV2_State_Map_Path mapPath {
            this,
            [](LV2_State_Map_Path_Handle, const char* path) -> char* {
                const std::string mapped = std::string("mapped:") + path;
                char* out = static_cast<char*>(std::malloc(mapped.size() + 1));
                std::memcpy(out, mapped.c_str(), mapped.size() + 1);
                return out;
            },
            [](LV2_State_Map_Path_Handle, const char* path) -> char* {
                std::string s(path);
                if (s.rfind("mapped:", 0) == 0)
                    s.erase(0, 7);

                char* out = static_cast<char*>(std::malloc(s.size() + 1));
                std::memcpy(out, s.c_str(), s.size() + 1);
                return out;
            }
        };
        LV2_State_Free_Path freePath {
            this,
            [](LV2_State_Free_Path_Handle, char* path) { std::free(path); }
        };
        LV2_Feature mapFeat { LV2_STATE__mapPath, &mapPath };
        LV2_Feature freeFeat { LV2_STATE__freePath, &freePath };
        std::vector<const LV2_Feature*> feats;
        if (withMapPath) {
            feats.push_back(&mapFeat);
            feats.push_back(&freeFeat);
        }
        feats.push_back(nullptr);

        return stateIface_->save(
            handle_,
            [](LV2_State_Handle h, uint32_t key, const void* val, size_t size, uint32_t type, uint32_t flags) -> LV2_State_Status {
                auto* st = static_cast<StateStore*>(h);
                std::lock_guard<std::mutex> lock(st->mutex);
                const auto* bytes = static_cast<const uint8_t*>(val);
                st->entries[key] = { std::vector<uint8_t>(bytes, bytes + size), type, flags };
                return LV2_STATE_SUCCESS;
            },
            &store, 0, feats.data());
    }

    LV2_State_Status restoreState(StateStore& store, bool withMapPath = true)
    {
        LV2_State_Map_Path mapPath {
            this,
            [](LV2_State_Map_Path_Handle, const char* path) -> char* {
                char* out = static_cast<char*>(std::malloc(std::strlen(path) + 1));
                std::strcpy(out, path);
                return out;
            },
            [](LV2_State_Map_Path_Handle, const char* path) -> char* {
                std::string s(path);
                if (s.rfind("mapped:", 0) == 0)
                    s.erase(0, 7);

                char* out = static_cast<char*>(std::malloc(s.size() + 1));
                std::memcpy(out, s.c_str(), s.size() + 1);
                return out;
            }
        };
        LV2_State_Free_Path freePath {
            this,
            [](LV2_State_Free_Path_Handle, char* path) { std::free(path); }
        };
        LV2_Feature mapFeat { LV2_STATE__mapPath, &mapPath };
        LV2_Feature freeFeat { LV2_STATE__freePath, &freePath };
        std::vector<const LV2_Feature*> feats;
        if (withMapPath) {
            feats.push_back(&mapFeat);
            feats.push_back(&freeFeat);
        }
        feats.push_back(nullptr);

        return stateIface_->restore(
            handle_,
            [](LV2_State_Handle h, uint32_t key, size_t* size, uint32_t* type, uint32_t* flags) -> const void* {
                auto* st = static_cast<StateStore*>(h);
                std::lock_guard<std::mutex> lock(st->mutex);
                auto it = st->entries.find(key);
                if (it == st->entries.end())
                    return nullptr;

                if (size)
                    *size = it->second.data.size();

                if (type)
                    *type = it->second.type;

                if (flags)
                    *flags = it->second.flags;

                return it->second.data.data();
            },
            &store, 0, feats.data());
    }

    std::atomic<int> midnamUpdates { 0 };
    std::atomic<int> displayDraws { 0 };
    std::mutex hmiMutex;
    MOD_HMI_LED_Colour lastLedColour = MOD_HMI_LED_Colour_Off;
    int lastLedBlink = 0;
    std::string lastHmiValue;
    float lastHmiIndicator = -1.0f;
    std::string lastPopup;

private:
    const LV2_Descriptor* desc_;
    UridMap urids_;
    Worker worker_;
    LV2_Handle handle_ = nullptr;

    const LV2_Worker_Interface* workerIface_ = nullptr;
    const LV2_State_Interface* stateIface_ = nullptr;
    const LV2_Options_Interface* optionsIface_ = nullptr;
    const LV2_Midnam_Interface* midnamIface_ = nullptr;
    const LV2_Inline_Display_Interface* displayIface_ = nullptr;
    const MOD_HMI_PluginNotification* hmiIface_ = nullptr;

    float sampleRateOpt_ = 48000.0f;
    int32_t maxBlockOpt_ = 512;
    std::array<LV2_Options_Option, 3> options_ {};
    LV2_Midnam midnamFeature_ {};
    LV2_Inline_Display displayFeature_ {};
    MOD_HMI_WidgetControl hmiFeature_ {};

    std::vector<uint8_t> inBuf_;
    std::vector<uint8_t> outBuf_;
    std::vector<float> controls_;
    LV2_Atom_Forge forge_ {};
    LV2_Atom_Forge_Frame inFrame_ {};
};

} // namespace lv2test
