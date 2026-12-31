#include "batteur.h"
#include "Player.h"
#include "VariedBeat.h"
#include <utility>

#ifdef __cplusplus
extern "C" {
#endif

batteur_beat_t* batteur_load_beat(const char* filename)
{
    if (!filename)
        return NULL;

    try {
        std::error_code ec;
        auto beat = batteur::BeatDescription::buildFromFile(filename, ec);
        if (ec || !beat)
            return NULL;

        return reinterpret_cast<batteur_beat_t*>(new batteur::VariedBeat { std::move(*beat) });
    } catch (...) {
        return NULL;
    }
}

batteur_beat_t* batteur_load_beat_from_string(const char* filename, const char* string)
{
    if (!filename || !string)
        return NULL;

    try {
        std::error_code ec;
        auto beat = batteur::BeatDescription::buildFromString(filename, string, ec);
        if (ec || !beat)
            return NULL;

        return reinterpret_cast<batteur_beat_t*>(new batteur::VariedBeat { std::move(*beat) });
    } catch (...) {
        return NULL;
    }
}

void batteur_free_beat(batteur_beat_t* beat)
{
    delete reinterpret_cast<batteur::VariedBeat*>(beat);
}

const char* batteur_get_beat_name(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    return self->name.c_str();
}

const char* batteur_get_beat_author(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    return self->author.c_str();
}

const char* batteur_get_beat_license(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    return self->license.c_str();
}

const char* batteur_get_beat_source(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    return self->source.c_str();
}

const char* batteur_get_beat_comment(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    return self->comment.c_str();
}

const char* batteur_get_part_name(batteur_beat_t* beat, int part_index)
{
    if (!beat)
        return {};

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    const auto numParts = static_cast<int>(self->parts.size());
    if (part_index < 0 || part_index >= numParts)
        return {};

    return self->parts[part_index].name.c_str();
}

int batteur_get_total_parts(batteur_beat_t* beat)
{
    if (!beat)
        return 0;

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    return static_cast<int>(self->parts.size());
}

int batteur_get_total_fills(batteur_beat_t* beat, int part_index)
{
    if (!beat)
        return 0;

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    const auto numParts = static_cast<int>(self->parts.size());
    if (part_index < 0 || part_index >= numParts)
        return 0;

    return static_cast<int>(self->parts[part_index].fills.size());
}

static const batteur::VariedSequence* loopOf(batteur_beat_t* beat, int part_index)
{
    if (!beat)
        return nullptr;

    const auto& parts = reinterpret_cast<batteur::VariedBeat*>(beat)->parts;
    if (part_index < 0 || part_index >= static_cast<int>(parts.size()))
        return nullptr;

    return &parts[static_cast<size_t>(part_index)].loop;
}

int batteur_get_total_loop_notes(batteur_beat_t* beat, int part_index)
{
    const auto* loop = loopOf(beat, part_index);
    return loop ? static_cast<int>(loop->size()) : 0;
}

bool batteur_get_loop_note(batteur_beat_t* beat, int part_index, int note_index, batteur_loop_note_t* note)
{
    const auto* loop = loopOf(beat, part_index);
    if (!loop || !note || note_index < 0 || note_index >= static_cast<int>(loop->size()))
        return false;

    const auto& hit = (*loop)[static_cast<size_t>(note_index)];
    const auto& written = reinterpret_cast<const batteur::VariedBeat*>(beat)->written;
    *note = { hit.timestamp, hit.number, hit.velocity, hit.busyness, hit.fastestSpeed * written.bpm,
        hit.accent, hit.tightVelocity, hit.looseShift };
    return true;
}

bool batteur_get_part_accent(batteur_beat_t* beat, int part_index, uint8_t* number, float* velocity)
{
    if (!beat)
        return false;

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    const auto numParts = static_cast<int>(self->parts.size());
    if (part_index < 0 || part_index >= numParts)
        return false;

    const auto& accent = self->parts[part_index].accent;
    if (!accent)
        return false;

    if (number)
        *number = accent->number;

    if (velocity)
        *velocity = accent->velocity;

    return true;
}

int batteur_get_time_numerator(batteur_beat_t* beat)
{
    if (!beat)
        return 0;

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    return self->signature.num;
}

int batteur_get_time_denominator(batteur_beat_t* beat)
{
    if (!beat)
        return 0;

    const auto* self = &reinterpret_cast<batteur::VariedBeat*>(beat)->written;
    return self->signature.denom;
}



batteur_player_t* batteur_new()
{
    return reinterpret_cast<batteur_player_t*>(new batteur::Player);
}

void batteur_free(batteur_player_t* player)
{
    delete reinterpret_cast<batteur::Player*>(player);
}

bool batteur_load(batteur_player_t* player, batteur_beat_t* beat)
{
    if (!player || !beat)
        return false;

    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->loadBeat(*reinterpret_cast<batteur::VariedBeat*>(beat));
}

void batteur_set_sample_rate(batteur_player_t* player, double sample_rate)
{
    if (!player)
        return;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    self->setSampleRate(sample_rate);
}

void batteur_note_cb(batteur_player_t* player, batteur_note_cb_t callback, void* cbdata)
{
    if (!player)
        return;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    if (!callback) {
        self->setNoteCallback({});
        return;
    }

    self->setNoteCallback([=](int delay, uint8_t number, float velocity) {
        callback(delay, number, velocity, cbdata);
    });
}

void batteur_set_tempo(batteur_player_t* player, double bpm)
{
    if (!player)
        return;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    self->setTempo(bpm);
}

void batteur_tick(batteur_player_t* player, int sample_count)
{
    if (!player)
        return;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    self->tick(sample_count);
}

void batteur_fill_in(batteur_player_t* player)
{
    if (!player)
        return;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    self->fillIn();
}

void batteur_break(batteur_player_t* player)
{
    if (!player)
        return;

    auto self = reinterpret_cast<batteur::Player*>(player);
    self->playBreak();
}

void batteur_next(batteur_player_t* player)
{
    if (!player)
        return;

    auto self = reinterpret_cast<batteur::Player*>(player);
    self->next();
}

void batteur_previous(batteur_player_t* player)
{
    if (!player)
        return;

    auto self = reinterpret_cast<batteur::Player*>(player);
    self->previous();
}

void batteur_go_to_part(batteur_player_t* player, int part_index)
{
    if (!player)
        return;

    auto self = reinterpret_cast<batteur::Player*>(player);
    self->goToPart(part_index);
}

void batteur_stop(batteur_player_t* player)
{
    if (!player)
        return;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    self->stop();
}

void batteur_start(batteur_player_t* player)
{
    if (!player)
        return;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    self->start();
}

void batteur_start_without_intro(batteur_player_t* player)
{
    if (!player)
        return;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    self->startWithoutIntro();
}

void batteur_all_off(batteur_player_t* player)
{
    if (!player)
        return;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    self->allOff();
}

bool batteur_playing(batteur_player_t* player)
{
    if (!player)
        return false;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->isPlaying();
}

double batteur_get_tempo(batteur_player_t* player)
{
    if (!player)
        return 120.0;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->getTempo();
}

void batteur_set_busyness(batteur_player_t* player, float busyness)
{
    if (!player)
        return;

    auto self = reinterpret_cast<batteur::Player*>(player);
    self->setBusyness(busyness);
}

float batteur_get_busyness(batteur_player_t* player)
{
    if (!player)
        return 0.0f;

    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->getBusyness();
}

void batteur_set_intensity(batteur_player_t* player, float intensity)
{
    if (!player)
        return;

    auto self = reinterpret_cast<batteur::Player*>(player);
    self->setIntensity(intensity);
}

float batteur_get_intensity(batteur_player_t* player)
{
    if (!player)
        return 0.0f;

    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->getIntensity();
}

float batteur_get_accent_velocity(batteur_player_t* player, float velocity)
{
    if (!player)
        return velocity;

    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->accentVelocity(velocity);
}

void batteur_set_tightness(batteur_player_t* player, float tightness)
{
    if (!player)
        return;

    auto self = reinterpret_cast<batteur::Player*>(player);
    self->setTightness(tightness);
}

float batteur_get_tightness(batteur_player_t* player)
{
    if (!player)
        return 0.0f;

    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->getTightness();
}

batteur_beat_t* batteur_get_current_beat(batteur_player_t* player)
{
    if (!player)
        return NULL;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    return (batteur_beat_t*)self->getBeat();
}

batteur_status_t batteur_get_status(batteur_player_t* player)
{
    using namespace batteur;

    if (!player)
        return BATTEUR_STOPPED;
    
    auto self = reinterpret_cast<Player*>(player);
    switch (self->getState()) {
    case Player::State::Stopped: return BATTEUR_STOPPED;
    case Player::State::Playing: return BATTEUR_PLAYING;
    case Player::State::Fill: return BATTEUR_FILL_IN;
    case Player::State::Next: return BATTEUR_NEXT;
    case Player::State::Intro: return BATTEUR_INTRO;
    case Player::State::Ending: return BATTEUR_ENDING;
    }

    return BATTEUR_STOPPED;
}

double batteur_get_bar_position(batteur_player_t* player)
{
    if (!player)
        return 0.0;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->getBarPosition();
}

double batteur_get_sequence_position(batteur_player_t* player)
{
    if (!player)
        return 0.0;

    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->getSequencePosition();
}

int batteur_get_part_index(batteur_player_t* player)
{
    if (!player)
        return 0;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->getPartIndex();
}

int batteur_get_fill_index(batteur_player_t* player)
{
    if (!player)
        return 0;
    
    auto self = reinterpret_cast<batteur::Player*>(player);
    return self->getFillIndex();
}

#ifdef __cplusplus
}
#endif
