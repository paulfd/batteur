#include "Performer.h"

#include "BeatDescription.h"

#include <cxxopts.hpp>
#include <sfizz.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace {

constexpr int blockSize { 512 };
constexpr float silence { 1e-4f }; // -80 dB
constexpr double maxTailSeconds { 10.0 };
constexpr float peakLevel { 0.891f }; // -1 dB

/// Interleaved stereo audio of the performance, up to the end of the last sound
std::vector<float> render(sfz::Sfizz& synth, const batteur_render::Performance& performance, double sampleRate)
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
                synth.hdNoteOn(delay, note->number, note->velocity);
            else
                synth.hdNoteOff(delay, note->number, 0.0f);
        }

        synth.renderBlock(channels, blockSize, 1);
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
std::set<int> findSilentNotes(sfz::Sfizz& synth, const batteur_render::Performance& performance)
{
    std::set<int> numbers;
    for (const auto& note : performance.notes)
        numbers.insert(note.number);

    std::set<int> silent;
    std::vector<float> left(blockSize);
    std::vector<float> right(blockSize);
    float* channels[2] = { left.data(), right.data() };
    for (const int number : numbers) {
        synth.allSoundOff();
        synth.hdNoteOn(0, number, 0.8f);
        synth.renderBlock(channels, blockSize, 1);
        if (synth.getNumActiveVoices() == 0)
            silent.insert(number);

        synth.hdNoteOff(0, number, 0.0f);
    }
    return silent;
}

bool writeWav(const std::string& path, const std::vector<float>& audio, float gain, int sampleRate)
{
    std::vector<char> bytes;
    bytes.reserve(44 + 2 * audio.size());
    const auto writeText = [&](const char* text) { bytes.insert(bytes.end(), text, text + 4); };
    const auto writeInteger = [&](uint32_t value, int size) {
        for (int i = 0; i < size; ++i)
            bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
    };

    const auto dataSize = static_cast<uint32_t>(2 * audio.size());
    writeText("RIFF");
    writeInteger(36 + dataSize, 4);
    writeText("WAVE");
    writeText("fmt ");
    writeInteger(16, 4);
    writeInteger(1, 2); // PCM
    writeInteger(2, 2); // channels
    writeInteger(sampleRate, 4);
    writeInteger(4 * sampleRate, 4); // bytes per second
    writeInteger(4, 2); // bytes per frame
    writeInteger(16, 2); // bits per sample
    writeText("data");
    writeInteger(dataSize, 4);
    for (const float sample : audio) {
        const auto value = std::lround(std::clamp(gain * sample, -1.0f, 1.0f) * 32767.0f);
        writeInteger(static_cast<uint32_t>(value), 2);
    }

    std::ofstream file { path, std::ios::binary };
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
    return !file.fail();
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

    sfz::Sfizz synth;
    synth.setSampleRate(static_cast<float>(sampleRate));
    synth.setSamplesPerBlock(blockSize);
    synth.setNumVoices(128);
    synth.enableFreeWheeling();
    if (!synth.loadSfzFile(sfzPath)) {
        std::cerr << "Failed to load SFZ '" << sfzPath << "'\n";
        return 1;
    }

    performanceOptions.sampleRate = sampleRate;
    const auto performance = batteur_render::perform(*beat, performanceOptions);
    const auto audio = render(synth, performance, sampleRate);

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

    if (!writeWav(outputPath, audio, peakLevel / peak, sampleRate)) {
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
