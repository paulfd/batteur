#include "Midi.h"
#include <algorithm>
#include <exception>
#include <libremidi/libremidi.hpp>
#include <optional>
#include <string_view>
#include <variant>

#ifdef __APPLE__
#include <CoreMIDI/CoreMIDI.h>
#endif

namespace batteur::standalone {

namespace {

    template <class Configuration>
    Configuration named(Configuration configuration)
    {
        std::visit([](auto& api) {
            if constexpr (requires { api.client_name; })
                api.client_name = "batteur";
        }, configuration);
        return configuration;
    }

    std::string nameOf(const libremidi::input_port& port)
    {
#ifdef __APPLE__
        if (!port.display_name.empty())
            return port.display_name;
#endif
        if (port.port_name.find(port.device_name) != std::string::npos)
            return port.port_name;

        return port.device_name + " " + port.port_name;
    }

    bool isSoftware(const libremidi::input_port& port)
    {
        if ((port.type & libremidi::transport_type::software) != 0)
            return true;

#ifdef __APPLE__
        MIDIObjectRef source = 0;
        MIDIObjectType type {};
        MIDIEntityRef entity = 0;
        if (MIDIObjectFindByUniqueID(static_cast<MIDIUniqueID>(port.port), &source, &type) == noErr)
            return MIDIEndpointGetEntity(source, &entity) != noErr || entity == 0;
#endif
        return false;
    }

} // namespace

struct MidiInputs::Impl {
    Impl(MidiQueue& queue, const std::string& choice)
        : queue(queue)
        , choice(choice)
    {
        libremidi::observer_configuration configuration;
        configuration.track_any = true;
        configuration.track_virtual = true;
        configuration.on_error = [this](auto&&...) { failed = true; };
        configuration.on_warning = [](auto&&...) {};
        try {
            observer.emplace(configuration, named(libremidi::midi1::observer_default_configuration()));
        } catch (const std::exception&) {
            failed = true;
        }
        if (failed || !observer || observer->get_current_api() == libremidi::API::DUMMY)
            observer.reset();
    }

    std::unique_ptr<libremidi::midi_in> createInput()
    {
        libremidi::input_configuration configuration;
        configuration.timestamps = libremidi::timestamp_mode::NoTimestamp;
        configuration.on_message = [this](const libremidi::message& message) { receive(message); };
        configuration.on_error = [](auto&&...) {};
        configuration.on_warning = [](auto&&...) {};
        try {
            return std::make_unique<libremidi::midi_in>(configuration, named(libremidi::midi1::in_default_configuration()));
        } catch (const std::exception&) {
            return nullptr;
        }
    }

    void receive(const libremidi::message& message)
    {
        if (message.bytes.empty() || message.bytes.size() > 3 || message.bytes[0] < 0x80 || message.bytes[0] >= 0xf0)
            return;

        MidiMessage copy { {}, MidiMessage::Clock::now() };
        std::copy(message.bytes.begin(), message.bytes.end(), copy.data.begin());
        queue.push(copy);
    }

    void releasePedal()
    {
        queue.push({ { 0xb0, 64, 0 }, MidiMessage::Clock::now() });
    }

    struct Input {
        std::string name;
        libremidi::port_handle handle;
        std::unique_ptr<libremidi::midi_in> port;
    };

    MidiQueue& queue;
    bool failed = false;
    std::string choice;
    std::optional<libremidi::observer> observer;
    std::unique_ptr<libremidi::midi_in> ownPort;
    std::vector<Input> inputs;
};

MidiInputs::MidiInputs(MidiQueue& queue, const std::string& choice)
    : impl_(std::make_unique<Impl>(queue, choice))
{
#ifndef _WIN32
    if (impl_->observer) {
        impl_->ownPort = impl_->createInput();
        if (impl_->ownPort)
            (void)impl_->ownPort->open_virtual_port("batteur");
    }
#endif
    update();
}

MidiInputs::~MidiInputs() = default;

std::string MidiInputs::portOf(const std::string& id)
{
    const std::string_view prefix = kPortPrefix;
    if (id.rfind(prefix, 0) == 0)
        return id.substr(prefix.size());

    return {};
}

std::vector<std::string> MidiInputs::ports() const
{
    std::vector<std::string> names;
    if (impl_->observer) {
        for (const libremidi::input_port& port : impl_->observer->get_input_ports())
            names.push_back(nameOf(port));
    }
    return names;
}

bool MidiInputs::connected() const
{
    return !impl_->inputs.empty();
}

void MidiInputs::choose(const std::string& id)
{
    impl_->choice = id;
    update();
}

void MidiInputs::update()
{
    if (!impl_->observer) {
        status_ = "MIDI is not available";
        return;
    }

    std::vector<libremidi::input_port> wanted;
    if (impl_->choice != kNone) {
        for (const libremidi::input_port& port : impl_->observer->get_input_ports()) {
            if (impl_->choice == kAll ? !isSoftware(port) : impl_->choice == idOf(nameOf(port)))
                wanted.push_back(port);
        }
    }

    const auto isGone = [&](const Impl::Input& input) {
        return std::none_of(wanted.begin(), wanted.end(), [&](const libremidi::input_port& port) {
            return port.port == input.handle && nameOf(port) == input.name;
        });
    };
    const auto gone = std::remove_if(impl_->inputs.begin(), impl_->inputs.end(), isGone);
    if (gone != impl_->inputs.end()) {
        impl_->inputs.erase(gone, impl_->inputs.end());
        impl_->releasePedal();
    }

    std::string connectedList;
    std::string refusedList;
    for (const libremidi::input_port& port : wanted) {
        const std::string name = nameOf(port);
        const bool isOpen = std::any_of(impl_->inputs.begin(), impl_->inputs.end(), [&](const Impl::Input& input) {
            return port.port == input.handle && name == input.name;
        });
        bool opened = isOpen;
        if (!isOpen) {
            auto input = impl_->createInput();
            opened = input && input->open_port(port, "batteur") == stdx::error {};
            if (opened)
                impl_->inputs.push_back({ name, port.port, std::move(input) });
        }
        std::string& list = opened ? connectedList : refusedList;
        list += (list.empty() ? "" : ", ") + name;
    }

    if (!refusedList.empty())
        status_ = "Can\u2019t open " + refusedList;
    else if (!connectedList.empty())
        status_ = connectedList;
    else if (impl_->choice == kNone)
        status_ = "No input chosen";
    else
        status_ = impl_->choice == kAll ? "No input connected" : "Input not connected";
}

} // namespace batteur::standalone
