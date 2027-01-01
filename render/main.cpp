// Only the WAV encoder is used
#define MA_NO_DEVICE_IO
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include "Performer.h"

#include "BeatDescription.h"

#include <cxxopts.hpp>
#include <sfizz.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

constexpr int blockSize { 512 };
constexpr float silence { 1e-4f }; // -80 dB
constexpr double maxTailSeconds { 10.0 };
constexpr float peakLevel { 0.891f }; // -1 dB

struct SynthDeleter {
    void operator()(sfizz_synth_t* synth) const { sfizz_free(synth); }
};

/// Interleaved stereo audio of the performance, up to the end of the last sound
std::vector<float> render(sfizz_synth_t* synth, const batteur_render::Performance& performance, double sampleRate)
{
    std::vector<float> audio;
    std::vector<float> left(blockSize);
    std::vector<float> right(blockSize);
    float* channels[2] = { left.data(), right.data() };

    auto note = performance.notes.begin();
    const auto maxTailBlocks = static_cast<int>(maxTailSeconds * sampleRate / blockSize);
    int tailBlocks = 0;
    for (int64_t blockStart = 0;; blockStart += blockSize) {
        for (; note != performance.notes.end() && note->time < blockStart + blockSize; ++note) {
            const auto delay = static_cast<int>(note->time - blockStart);
            if (note->velocity > 0.0f)
                sfizz_send_hd_note_on(synth, delay, note->number, note->velocity);
            else
                sfizz_send_hd_note_off(synth, delay, note->number, 0.0f);
        }

        sfizz_render_block(synth, channels, 2, blockSize);
        float peak = 0.0f;
        for (int i = 0; i < blockSize; ++i) {
            audio.push_back(left[i]);
            audio.push_back(right[i]);
            peak = std::max({ peak, std::abs(left[i]), std::abs(right[i]) });
        }

        if (note == performance.notes.end() && (peak < silence || ++tailBlocks >= maxTailBlocks))
            return audio;
    }
}

/// The notes of the performance that the instrument does not play
std::set<int> findSilentNotes(sfizz_synth_t* synth, const batteur_render::Performance& performance)
{
    std::set<int> numbers;
    for (const auto& note : performance.notes)
        numbers.insert(note.number);

    std::set<int> silent;
    std::vector<float> left(blockSize);
    std::vector<float> right(blockSize);
    float* channels[2] = { left.data(), right.data() };
    for (const int number : numbers) {
        sfizz_all_sound_off(synth);
        sfizz_send_hd_note_on(synth, 0, number, 0.8f);
        sfizz_render_block(synth, channels, 2, blockSize);
        if (sfizz_get_num_active_voices(synth) == 0)
            silent.insert(number);

        sfizz_send_hd_note_off(synth, 0, number, 0.0f);
    }
    return silent;
}

bool writeWav(const std::string& path, std::vector<float> audio, float gain, int sampleRate)
{
    for (float& sample : audio)
        sample *= gain;

    std::vector<ma_int16> pcm(audio.size());
    ma_pcm_f32_to_s16(pcm.data(), audio.data(), audio.size(), ma_dither_mode_triangle);

    const auto config = ma_encoder_config_init(ma_encoding_format_wav, ma_format_s16, 2, static_cast<ma_uint32>(sampleRate));
    ma_encoder encoder;
    if (ma_encoder_init_file(path.c_str(), &config, &encoder) != MA_SUCCESS)
        return false;

    const ma_uint64 frames = pcm.size() / 2;
    ma_uint64 written { 0 };
    const auto result = ma_encoder_write_pcm_frames(&encoder, pcm.data(), frames, &written);
    ma_encoder_uninit(&encoder);
    return result == MA_SUCCESS && written == frames;
}

}

int main(int argc, char** argv)
{
    std::string beatPath;
    std::string sfzPath;
    std::string outputPath;
    int sampleRate { 48000 };
    batteur_render::PerformanceOptions performanceOptions;

    cxxopts::Options options("batteur-render",
        "Play a beat with an SFZ instrument, using its fills, transitions and accents, into a WAV file.");
    options.add_options()
        ("b,beat", "batteur beat description file (JSON or Yamaha style)", cxxopts::value(beatPath))
        ("s,sfz", "SFZ instrument file", cxxopts::value(sfzPath))
        ("o,output", "output WAV file", cxxopts::value(outputPath))
        ("d,duration", "play for at least this long, in seconds, before the ending",
            cxxopts::value(performanceOptions.minimumSeconds)->default_value("60"))
        ("t,tempo", "tempo in BPM, 0 for the one of the beat",
            cxxopts::value(performanceOptions.tempo)->default_value("0"))
        ("busyness", "from -1 for the bare pulse to 1 for more ornaments",
            cxxopts::value(performanceOptions.busyness)->default_value("0"))
        ("intensity", "from -1 for a soft touch to 1 for hard hits",
            cxxopts::value(performanceOptions.intensity)->default_value("0"))
        ("tightness", "from -1 for a loose drummer to 1 for hits right on the grid",
            cxxopts::value(performanceOptions.tightness)->default_value("0"))
        ("seed", "change it for another performance of the same beat",
            cxxopts::value(performanceOptions.seed)->default_value("1"))
        ("r,sample-rate", "audio sample rate in Hz", cxxopts::value(sampleRate)->default_value("48000"))
        ("h,help", "print usage");

    try {
        const auto arguments = options.parse(argc, argv);
        if (arguments.count("help") > 0) {
            std::cout << options.help();
            return 0;
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }

    if (beatPath.empty() || sfzPath.empty() || outputPath.empty()) {
        std::cerr << "The --beat, --sfz and --output files are needed\n\n" << options.help();
        return 2;
    }

    const auto inRange = [](double value, double low, double high) { return value >= low && value <= high; };
    if (!inRange(sampleRate, 8000, 192000) || !inRange(performanceOptions.minimumSeconds, 0.0, 3600.0)
        || (performanceOptions.tempo != 0.0 && !inRange(performanceOptions.tempo, 20.0, 400.0))) {
        std::cerr << "The sample rate must be within 8000-192000, the duration 0-3600 and the tempo 20-400\n";
        return 2;
    }

    std::error_code error;
    const auto beat = batteur::BeatDescription::buildFromFile(beatPath, error);
    if (error || !beat) {
        std::cerr << "Failed to load beat '" << beatPath << "': " << error.message() << '\n';
        return 1;
    }

    const std::unique_ptr<sfizz_synth_t, SynthDeleter> synthOwner { sfizz_create_synth() };
    sfizz_synth_t* synth = synthOwner.get();
    sfizz_set_sample_rate(synth, static_cast<float>(sampleRate));
    sfizz_set_samples_per_block(synth, blockSize);
    sfizz_set_num_voices(synth, 128);
    sfizz_enable_freewheeling(synth);
    if (!sfizz_load_file(synth, sfzPath.c_str())) {
        std::cerr << "Failed to load SFZ '" << sfzPath << "'\n";
        return 1;
    }

    performanceOptions.sampleRate = sampleRate;
    const auto performance = batteur_render::perform(*beat, performanceOptions);
    auto audio = render(synth, performance, sampleRate);

    const auto silentNotes = findSilentNotes(synth, performance);
    if (!silentNotes.empty()) {
        std::cerr << "Warning: the instrument has no sound for the notes";
        for (const int number : silentNotes)
            std::cerr << ' ' << number;

        std::cerr << '\n';
    }

    float peak = 0.0f;
    for (const float sample : audio)
        peak = std::max(peak, std::abs(sample));

    if (peak < silence) {
        std::cerr << "Nothing was heard, not writing '" << outputPath << "'\n";
        return 1;
    }

    if (!writeWav(outputPath, std::move(audio), peakLevel / peak, sampleRate)) {
        std::cerr << "Failed to write '" << outputPath << "'\n";
        return 1;
    }

    std::cout << beat->name << '\n';
    for (const auto& cue : performance.cues) {
        const auto seconds = static_cast<int>(cue.time / sampleRate);
        std::printf("%3d:%02d  %s\n", seconds / 60, seconds % 60, cue.name.c_str());
    }
    return 0;
}
