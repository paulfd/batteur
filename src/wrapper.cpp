#include "batteur.h"
#include "Player.h"
#include "VariedBeat.h"
#include <utility>

// What the handles are, for this file only
struct batteur_beat_t : batteur::VariedBeat {
    using VariedBeat::VariedBeat;
};

struct batteur_player_t : batteur::Player { };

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

        return new batteur_beat_t { std::move(*beat) };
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

        return new batteur_beat_t { std::move(*beat) };
    } catch (...) {
        return NULL;
    }
}

void batteur_free_beat(batteur_beat_t* beat)
{
    delete beat;
}

const char* batteur_get_beat_name(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    return beat->written.name.c_str();
}

const char* batteur_get_beat_author(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    return beat->written.author.c_str();
}

const char* batteur_get_beat_license(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    return beat->written.license.c_str();
}

const char* batteur_get_beat_source(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    return beat->written.source.c_str();
}

const char* batteur_get_beat_comment(batteur_beat_t* beat)
{
    if (!beat)
        return {};

    return beat->written.comment.c_str();
}

static const batteur::VariedBeat::Part* partOf(const batteur_beat_t* beat, int part_index)
{
    if (!beat || part_index < 0 || part_index >= static_cast<int>(beat->parts.size()))
        return nullptr;

    return &beat->parts[static_cast<size_t>(part_index)];
}

const char* batteur_get_part_name(batteur_beat_t* beat, int part_index)
{
    if (!partOf(beat, part_index))
        return {};

    return beat->written.parts[static_cast<size_t>(part_index)].name.c_str();
}

int batteur_get_total_parts(batteur_beat_t* beat)
{
    if (!beat)
        return 0;

    return static_cast<int>(beat->parts.size());
}

int batteur_get_total_fills(batteur_beat_t* beat, int part_index)
{
    const auto* part = partOf(beat, part_index);
    return part ? static_cast<int>(part->fills.size()) : 0;
}

int batteur_get_loop_bars(batteur_beat_t* beat, int part_index)
{
    const auto* part = partOf(beat, part_index);
    return part ? static_cast<int>(part->loop.totalBars) : 0;
}

int batteur_get_total_loop_notes(batteur_beat_t* beat, int part_index)
{
    const auto* part = partOf(beat, part_index);
    return part ? static_cast<int>(part->loop.size()) : 0;
}

bool batteur_get_loop_note(batteur_beat_t* beat, int part_index, int note_index, batteur_loop_note_t* note)
{
    const auto* part = partOf(beat, part_index);
    if (!part || !note || note_index < 0 || note_index >= static_cast<int>(part->loop.size()))
        return false;

    const auto& hit = part->loop[static_cast<size_t>(note_index)];
    *note = { hit.timestamp, hit.number, hit.velocity, hit.busyness, hit.fastestSpeed * beat->written.bpm,
        hit.accent, hit.tightVelocity, hit.looseShift };
    return true;
}

bool batteur_get_part_accent(batteur_beat_t* beat, int part_index, uint8_t* number, float* velocity)
{
    if (!partOf(beat, part_index))
        return false;

    const auto& accent = beat->written.parts[static_cast<size_t>(part_index)].accent;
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

    return beat->written.signature.num;
}

int batteur_get_time_denominator(batteur_beat_t* beat)
{
    if (!beat)
        return 0;

    return beat->written.signature.denom;
}

batteur_player_t* batteur_new()
{
    return new batteur_player_t;
}

void batteur_free(batteur_player_t* player)
{
    delete player;
}

bool batteur_load(batteur_player_t* player, batteur_beat_t* beat)
{
    if (!player || !beat)
        return false;

    return player->loadBeat(*beat);
}

void batteur_set_sample_rate(batteur_player_t* player, double sample_rate)
{
    if (!player)
        return;

    player->setSampleRate(sample_rate);
}

void batteur_note_cb(batteur_player_t* player, batteur_note_cb_t callback, void* cbdata)
{
    if (!player)
        return;

    if (!callback) {
        player->setNoteCallback({});
        return;
    }

    player->setNoteCallback([=](int delay, uint8_t number, float velocity) {
        callback(delay, number, velocity, cbdata);
    });
}

void batteur_set_tempo(batteur_player_t* player, double bpm)
{
    if (!player)
        return;

    player->setTempo(bpm);
}

void batteur_tick(batteur_player_t* player, int sample_count)
{
    if (!player)
        return;

    player->tick(sample_count);
}

void batteur_fill_in(batteur_player_t* player)
{
    if (!player)
        return;

    player->fillIn();
}

void batteur_break(batteur_player_t* player)
{
    if (!player)
        return;

    player->playBreak();
}

void batteur_next(batteur_player_t* player)
{
    if (!player)
        return;

    player->next();
}

void batteur_previous(batteur_player_t* player)
{
    if (!player)
        return;

    player->previous();
}

void batteur_go_to_part(batteur_player_t* player, int part_index)
{
    if (!player)
        return;

    player->goToPart(part_index);
}

void batteur_stop(batteur_player_t* player)
{
    if (!player)
        return;

    player->stop();
}

void batteur_start(batteur_player_t* player)
{
    if (!player)
        return;

    player->start();
}

void batteur_start_without_intro(batteur_player_t* player)
{
    if (!player)
        return;

    player->startWithoutIntro();
}

void batteur_all_off(batteur_player_t* player)
{
    if (!player)
        return;

    player->allOff();
}

bool batteur_playing(batteur_player_t* player)
{
    if (!player)
        return false;

    return player->isPlaying();
}

double batteur_get_tempo(batteur_player_t* player)
{
    if (!player)
        return 120.0;

    return player->getTempo();
}

void batteur_set_busyness(batteur_player_t* player, float busyness)
{
    if (!player)
        return;

    player->setBusyness(busyness);
}

float batteur_get_busyness(batteur_player_t* player)
{
    if (!player)
        return 0.0f;

    return player->getBusyness();
}

void batteur_set_intensity(batteur_player_t* player, float intensity)
{
    if (!player)
        return;

    player->setIntensity(intensity);
}

float batteur_get_intensity(batteur_player_t* player)
{
    if (!player)
        return 0.0f;

    return player->getIntensity();
}

float batteur_get_accent_velocity(batteur_player_t* player, float velocity)
{
    if (!player)
        return velocity;

    return player->accentVelocity(velocity);
}

void batteur_set_tightness(batteur_player_t* player, float tightness)
{
    if (!player)
        return;

    player->setTightness(tightness);
}

float batteur_get_tightness(batteur_player_t* player)
{
    if (!player)
        return 0.0f;

    return player->getTightness();
}

batteur_beat_t* batteur_get_current_beat(batteur_player_t* player)
{
    if (!player)
        return NULL;

    return const_cast<batteur_beat_t*>(static_cast<const batteur_beat_t*>(player->getBeat()));
}

batteur_status_t batteur_get_status(batteur_player_t* player)
{
    using namespace batteur;

    if (!player)
        return BATTEUR_STOPPED;

    switch (player->getState()) {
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

    return player->getBarPosition();
}

double batteur_get_sequence_position(batteur_player_t* player)
{
    if (!player)
        return 0.0;

    return player->getSequencePosition();
}

int batteur_get_part_index(batteur_player_t* player)
{
    if (!player)
        return 0;

    return player->getPartIndex();
}

int batteur_get_fill_index(batteur_player_t* player)
{
    if (!player)
        return 0;

    return player->getFillIndex();
}

#ifdef __cplusplus
}
#endif
