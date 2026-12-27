#pragma once

#include "../core/Types.h"
#include <cstdint>
#include <mutex>
#include <vector>

namespace batteur::clap {

struct UiEvent {
    enum class Type : uint8_t {
        BeginEdit,
        Value,
        EndEdit,
        Action,
        CancelPendingBeat,
        ResetTempo,
    };

    Type type = Type::Value;
    plugin::ParamId param = plugin::ParamId::MainSwitch;
    plugin::Action action = plugin::Action::Start;
    float value = 0.0f;
};

/**
 * @brief Non-blocking UI -> audio thread queue (modeled on sfizz-ui UiQueue.h).
 *
 * Audio thread uses std::try_to_lock and skips draining if the UI thread is
 * currently pushing; the next audio cycle picks up the events.
 */
class UiQueue {
public:
    void send(const UiEvent& event)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        events_.push_back(event);
    }

    template <typename Fn>
    void receive(Fn&& onEvent)
    {
        {
            std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
            if (!lock)
                return;

            received_.swap(events_);
        }
        for (const UiEvent& event : received_)
            onEvent(event);

        received_.clear();
    }

private:
    std::mutex mutex_;
    std::vector<UiEvent> events_;
    std::vector<UiEvent> received_;
};

} // namespace batteur::clap
