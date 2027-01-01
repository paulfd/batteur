// The functions that the audio worklet calls: batteur plays the beat, and its
// notes go to sfizz at the right sample of the block.

#include <batteur.h>
#include <sfizz.h>
#include <emscripten/emscripten.h>
#include <array>
#include <cmath>
#include <sstream>
#include <string>

namespace {

constexpr int blockSize { 128 }; // The fixed block size of the audio worklets
constexpr uint8_t defaultAccentNote { 49 };
constexpr float defaultAccentVelocity { 0.787f };

struct Engine {
    float sampleRate { 48000.0f };
    sfizz_synth_t* synth { nullptr }; // Plays the notes
    sfizz_synth_t* next { nullptr }; // Loads a kit, while the other one plays
    sfizz_synth_t* previous { nullptr }; // Ends the notes of the previous kit
    sfizz_file_source_t* files { nullptr };
    batteur_player_t* player { nullptr };
    batteur_beat_t* beat { nullptr };
    batteur_beat_t* nextBeat { nullptr }; // Replaces the other one on the next bar line
    double nextTempo { 120.0 };
    int delay { 0 }; // Where batteur is in the block
    bool ending { false }; // batteur gets the request at the next tick
    bool silencing { false };
    int accentNote { -1 };
    std::array<std::array<float, blockSize>, 2> output {};
    std::array<std::array<float, blockSize>, 2> tail {};
    std::array<float, 128> hits {}; // The velocities of the notes since the last read
    std::string text; // Backs the strings given to JavaScript
};

Engine engine;

sfizz_synth_t* createSynth()
{
    sfizz_synth_t* synth = sfizz_create_synth();
    sfizz_set_sample_rate(synth, engine.sampleRate);
    sfizz_set_samples_per_block(synth, blockSize);
    return synth;
}

void freeSynth(sfizz_synth_t*& synth)
{
    if (synth)
        sfizz_free(synth);

    synth = nullptr;
}

void playNote(int delay, uint8_t number, float value, void*)
{
    delay += engine.delay;
    if (value > 0.0f) {
        sfizz_send_hd_note_on(engine.synth, delay, number, value);
        if (number < engine.hits.size())
            engine.hits[number] = value;
    } else {
        sfizz_send_hd_note_off(engine.synth, delay, number, 0.0f);
    }
}

void loadNextBeat()
{
    batteur_load(engine.player, engine.nextBeat);
    batteur_set_tempo(engine.player, engine.nextTempo);
    batteur_free_beat(engine.beat);
    engine.beat = engine.nextBeat;
    engine.nextBeat = nullptr;
}

int samplesToBarLine()
{
    const double beats = batteur_get_time_numerator(engine.beat) - batteur_get_bar_position(engine.player);
    const double quarters = beats * 4.0 / batteur_get_time_denominator(engine.beat);
    return static_cast<int>(quarters * 60.0 / batteur_get_tempo(engine.player) * engine.sampleRate);
}

void tick()
{
    const auto status = batteur_get_status(engine.player);
    if (engine.nextBeat && status == BATTEUR_STOPPED)
        loadNextBeat();

    // An ending goes on up to its last note
    const bool changesBeat = engine.nextBeat && status != BATTEUR_ENDING && !engine.ending;
    engine.ending = false;
    const int barLine = changesBeat ? samplesToBarLine() : blockSize;
    if (barLine >= blockSize) {
        batteur_tick(engine.player, blockSize);
        return;
    }

    if (barLine > 0)
        batteur_tick(engine.player, barLine);

    loadNextBeat();
    batteur_start_without_intro(engine.player);
    engine.delay = barLine;
    batteur_tick(engine.player, blockSize - barLine);
    engine.delay = 0;
}

void addPrevious()
{
    float* tails[] { engine.tail[0].data(), engine.tail[1].data() };
    sfizz_render_block(engine.previous, tails, 2, blockSize);
    for (size_t c = 0; c < engine.output.size(); ++c) {
        for (int i = 0; i < blockSize; ++i)
            engine.output[c][i] += engine.tail[c][i];
    }

    if (sfizz_get_num_active_voices(engine.previous) == 0)
        freeSynth(engine.previous);
}

void silence()
{
    // A short fade avoids a click
    for (auto& channel : engine.output) {
        for (int i = 0; i < blockSize; ++i)
            channel[i] *= 1.0f - static_cast<float>(i + 1) / blockSize;
    }

    batteur_all_off(engine.player);
    sfizz_all_sound_off(engine.synth);
    freeSynth(engine.previous);
    engine.hits.fill(0.0f);
    engine.accentNote = -1;
    engine.ending = false;
    engine.silencing = false;
}

}

extern "C" {

EMSCRIPTEN_KEEPALIVE void engine_create(float sampleRate)
{
    engine.sampleRate = sampleRate;
    engine.synth = createSynth();
    engine.files = sfizz_create_memory_file_source();

    engine.player = batteur_new();
    batteur_set_sample_rate(engine.player, sampleRate);
    batteur_note_cb(engine.player, &playNote, nullptr);
}

// The kit

EMSCRIPTEN_KEEPALIVE void engine_add_file(const char* path, const uint8_t* data, size_t size)
{
    sfizz_add_memory_file(engine.files, path, data, size);
}

EMSCRIPTEN_KEEPALIVE void engine_remove_file(const char* path)
{
    sfizz_remove_memory_file(engine.files, path);
}

EMSCRIPTEN_KEEPALIVE void engine_prepare_kit()
{
    freeSynth(engine.next);
    engine.next = createSynth();
}

/**
 * Load an SFZ file that was added, with the samples that were added. Loading it again
 * with more samples only reads the new ones, so that a kit can load in short steps.
 */
EMSCRIPTEN_KEEPALIVE bool engine_load_kit(const char* path)
{
    return sfizz_load_file_from_source(engine.next, path, engine.files);
}

/**
 * Play the next notes with the kit that was loaded.
 */
EMSCRIPTEN_KEEPALIVE void engine_use_kit()
{
    freeSynth(engine.previous);
    engine.previous = engine.synth;
    engine.synth = engine.next;
    engine.next = nullptr;
}

/**
 * List the files that the last load did not find, one per line.
 */
EMSCRIPTEN_KEEPALIVE const char* engine_missing_files()
{
    engine.text.clear();
    sfizz_value_t count = sfizz_value_int(0);
    sfizz_query_instrument(engine.next, "/num_missing_files", &count);
    for (int i = 0; i < count.i; ++i) {
        sfizz_value_t file;
        const std::string path = "/missing_file" + std::to_string(i);
        if (sfizz_query_instrument(engine.next, path.c_str(), &file) && file.type == 's') {
            engine.text += file.s;
            engine.text += '\n';
        }
    }

    return engine.text.c_str();
}

// The beat

EMSCRIPTEN_KEEPALIVE void engine_cancel_beat()
{
    if (engine.nextBeat)
        batteur_free_beat(engine.nextBeat);

    engine.nextBeat = nullptr;
}

/**
 * Load a beat. If another one plays, the new one starts on the next bar line.
 */
EMSCRIPTEN_KEEPALIVE bool engine_load_beat(const char* name, const char* json, double bpm)
{
    batteur_beat_t* beat = batteur_load_beat_from_string(name, json);
    if (!beat)
        return false;

    if (batteur_get_total_parts(beat) == 0) {
        batteur_free_beat(beat);
        return false;
    }

    engine_cancel_beat();
    engine.nextBeat = beat;
    engine.nextTempo = bpm;
    // Without waiting for the audio, which can be suspended
    if (batteur_get_status(engine.player) == BATTEUR_STOPPED)
        loadNextBeat();

    return true;
}

/**
 * List the loop of each part as JSON, with its number of bars and its hits, including those
 * that the busyness can add: [position, note, velocity, busyness, fastest tempo or null,
 * accent, tight velocity, loose shift]. The position and the shift are in beats of the signature.
 * This only needs the beat, and not the rest of the engine.
 */
EMSCRIPTEN_KEEPALIVE const char* engine_describe_loops(const char* name, const char* json)
{
    batteur_beat_t* beat = batteur_load_beat_from_string(name, json);
    std::ostringstream text;
    text.precision(5); // Enough to draw them
    text << '[';
    for (int part = 0; part < batteur_get_total_parts(beat); ++part) {
        text << (part > 0 ? "," : "") << "{\"bars\":" << batteur_get_loop_bars(beat, part) << ",\"hits\":[";
        for (int i = 0; i < batteur_get_total_loop_notes(beat, part); ++i) {
            batteur_loop_note_t note;
            batteur_get_loop_note(beat, part, i, &note);
            const double beatsPerQuarter = batteur_get_time_denominator(beat) / 4.0;
            text << (i > 0 ? ",[" : "[") << note.position * beatsPerQuarter << ',' << static_cast<int>(note.number)
                << ',' << note.velocity << ',' << note.busyness << ',';
            if (std::isfinite(note.fastest_tempo))
                text << note.fastest_tempo;
            else
                text << "null";

            text << ',' << note.accent << ',' << note.tight_velocity << ',' << note.loose_shift * beatsPerQuarter << ']';
        }
        text << "]}";
    }
    text << ']';
    batteur_free_beat(beat);
    engine.text = text.str();
    return engine.text.c_str();
}

EMSCRIPTEN_KEEPALIVE bool engine_beat_waits() { return engine.nextBeat != nullptr; }

EMSCRIPTEN_KEEPALIVE void engine_start() { batteur_start(engine.player); }
EMSCRIPTEN_KEEPALIVE void engine_fill_in() { batteur_fill_in(engine.player); }
EMSCRIPTEN_KEEPALIVE void engine_go_to_part(int partIndex) { batteur_go_to_part(engine.player, partIndex); }
EMSCRIPTEN_KEEPALIVE void engine_break() { batteur_break(engine.player); }
EMSCRIPTEN_KEEPALIVE void engine_end()
{
    engine.ending = true;
    batteur_stop(engine.player);
}

EMSCRIPTEN_KEEPALIVE void engine_silence() { engine.silencing = true; }

EMSCRIPTEN_KEEPALIVE void engine_set_tempo(double bpm, double nextBpm)
{
    batteur_set_tempo(engine.player, bpm);
    engine.nextTempo = nextBpm;
}

EMSCRIPTEN_KEEPALIVE void engine_set_feel(float busyness, float intensity, float tightness)
{
    batteur_set_busyness(engine.player, busyness);
    batteur_set_intensity(engine.player, intensity);
    batteur_set_tightness(engine.player, tightness);
}

EMSCRIPTEN_KEEPALIVE void engine_accent(bool pressed)
{
    if (engine.accentNote >= 0) {
        playNote(0, static_cast<uint8_t>(engine.accentNote), 0.0f, nullptr);
        engine.accentNote = -1;
    }

    if (!pressed)
        return;

    uint8_t note { defaultAccentNote };
    float velocity { defaultAccentVelocity };
    batteur_get_part_accent(engine.beat, batteur_get_part_index(engine.player), &note, &velocity);
    playNote(0, note, batteur_get_accent_velocity(engine.player, velocity), nullptr);
    engine.accentNote = note;
}

EMSCRIPTEN_KEEPALIVE int engine_status() { return batteur_get_status(engine.player); }
EMSCRIPTEN_KEEPALIVE int engine_total_parts() { return batteur_get_total_parts(engine.beat); }
EMSCRIPTEN_KEEPALIVE int engine_part() { return batteur_get_part_index(engine.player); }
EMSCRIPTEN_KEEPALIVE int engine_fill() { return batteur_get_fill_index(engine.player); }
EMSCRIPTEN_KEEPALIVE double engine_tempo() { return batteur_get_tempo(engine.player); }
EMSCRIPTEN_KEEPALIVE double engine_bar_position() { return batteur_get_bar_position(engine.player); }
EMSCRIPTEN_KEEPALIVE double engine_sequence_position()
{
    return batteur_get_sequence_position(engine.player) * batteur_get_time_denominator(engine.beat) / 4.0;
}

// The audio

EMSCRIPTEN_KEEPALIVE float* engine_hits() { return engine.hits.data(); }
EMSCRIPTEN_KEEPALIVE const float* engine_output(int channel) { return engine.output[channel].data(); }

EMSCRIPTEN_KEEPALIVE void engine_render()
{
    if (!engine.silencing)
        tick();

    float* channels[] { engine.output[0].data(), engine.output[1].data() };
    sfizz_render_block(engine.synth, channels, 2, blockSize);
    if (engine.previous)
        addPrevious();

    if (engine.silencing)
        silence();
}

}
