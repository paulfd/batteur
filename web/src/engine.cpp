// The functions that the audio worklet calls: batteur plays the beat, and its
// notes go to sfizz at the right sample of the block.

#include <batteur.h>
#include <sfizz.h>
#include <emscripten/emscripten.h>
#include <array>
#include <string>
#include <vector>

namespace {

constexpr int blockSize { 128 }; // The fixed block size of the audio worklets
constexpr uint8_t defaultAccentNote { 49 };
constexpr float defaultAccentVelocity { 0.787f };

struct Engine {
    sfizz_synth_t* synth { nullptr };
    sfizz_file_source_t* files { nullptr };
    batteur_player_t* player { nullptr };
    batteur_beat_t* beat { nullptr };
    int accentNote { -1 };
    std::array<std::array<float, blockSize>, 2> output {};
    std::array<float, 128> hits {}; // The velocities of the notes since the last read
    std::string text; // Backs the strings given to JavaScript
};

Engine engine;

void playNote(int delay, uint8_t number, float value, void*)
{
    if (value > 0.0f) {
        sfizz_send_hd_note_on(engine.synth, delay, number, value);
        if (number < engine.hits.size())
            engine.hits[number] = value;
    } else {
        sfizz_send_hd_note_off(engine.synth, delay, number, 0.0f);
    }
}

}

extern "C" {

EMSCRIPTEN_KEEPALIVE void engine_create(float sampleRate)
{
    engine.synth = sfizz_create_synth();
    engine.files = sfizz_create_memory_file_source();
    sfizz_set_sample_rate(engine.synth, sampleRate);
    sfizz_set_samples_per_block(engine.synth, blockSize);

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

/**
 * Load an SFZ file that was added. Unless it returns false, engine_missing_files()
 * tells the samples to add before loading it again.
 */
EMSCRIPTEN_KEEPALIVE bool engine_load_kit(const char* path)
{
    return sfizz_load_file_from_source(engine.synth, path, engine.files);
}

/**
 * List the files that the last load did not find, one per line.
 */
EMSCRIPTEN_KEEPALIVE const char* engine_missing_files()
{
    engine.text.clear();
    const int count = static_cast<int>(sfizz_get_num_missing_files(engine.synth));
    for (int i = 0; i < count; ++i) {
        engine.text += sfizz_get_missing_file(engine.synth, i);
        engine.text += '\n';
    }

    return engine.text.c_str();
}

// The beat

EMSCRIPTEN_KEEPALIVE bool engine_load_beat(const char* name, const char* json)
{
    batteur_beat_t* beat = batteur_load_beat_from_string(name, json);
    if (!beat)
        return false;

    if (!batteur_load(engine.player, beat)) {
        batteur_free_beat(beat);
        return false;
    }

    batteur_free_beat(engine.beat);
    engine.beat = beat;
    return true;
}

EMSCRIPTEN_KEEPALIVE void engine_start() { batteur_start(engine.player); }
EMSCRIPTEN_KEEPALIVE void engine_fill_in() { batteur_fill_in(engine.player); }
EMSCRIPTEN_KEEPALIVE void engine_next() { batteur_next(engine.player); }
EMSCRIPTEN_KEEPALIVE void engine_end() { batteur_stop(engine.player); }
EMSCRIPTEN_KEEPALIVE void engine_set_tempo(double bpm) { batteur_set_tempo(engine.player, bpm); }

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
    playNote(0, note, velocity, nullptr);
    engine.accentNote = note;
}

EMSCRIPTEN_KEEPALIVE int engine_status() { return batteur_get_status(engine.player); }
EMSCRIPTEN_KEEPALIVE int engine_part() { return batteur_get_part_index(engine.player); }
EMSCRIPTEN_KEEPALIVE int engine_fill() { return batteur_get_fill_index(engine.player); }
EMSCRIPTEN_KEEPALIVE double engine_bar_position() { return batteur_get_bar_position(engine.player); }

// The audio

EMSCRIPTEN_KEEPALIVE float* engine_hits() { return engine.hits.data(); }
EMSCRIPTEN_KEEPALIVE const float* engine_output(int channel) { return engine.output[channel].data(); }

EMSCRIPTEN_KEEPALIVE void engine_render()
{
    batteur_tick(engine.player, blockSize);
    float* channels[] { engine.output[0].data(), engine.output[1].data() };
    sfizz_render_block(engine.synth, channels, 2, blockSize);
}

}
