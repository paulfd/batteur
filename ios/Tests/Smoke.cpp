#include "Engine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::fprintf(stderr, "Line %d: %s failed\n", __LINE__, #condition); \
            return 1;                                                           \
        }                                                                       \
    } while (0)

static int testHolds(const char* singlePart)
{
    std::unique_ptr<BTPlayer, decltype(&btDestroy)> owner(btCreate(), btDestroy);
    auto* p = owner.get();
    CHECK(p);
    auto advance = [&](int ms) {
        float left[480], right[480];
        for (int frames = ms * 48; frames > 0; frames -= 480)
            btRender(p, left, right, std::min(frames, 480));
        return btPoll(p);
    };
    auto release = [&] {
        btNote(p, 12, 0);
        return advance(10);
    };
    auto settledPart = [&] {
        auto s = advance(10);
        for (int i = 0; i < 600 && s.state != 2; ++i)
            s = advance(10);
        return s.state == 2 ? s.part : -1;
    };
    constexpr uint32_t gold = 0xfff2c14e, teal = 0xff6fc3b2, grey = 0xffc9d6e2;
    const auto initial = advance(10);
    CHECK(std::string(initial.id) == "Rock.json" && !initial.feedback.canMove);
    btNote(p, 14, 127);
    auto s = advance(10);
    CHECK(s.state == 2 && s.part == 0 && s.count == 3 && s.tempo == 120);
    CHECK(s.feedback.holdLegend && std::string(s.feedback.holdLegend) == "Pick part");

    // At 120 BPM the initial 750 ms is followed by one second per part.
    btNote(p, 12, 127);
    auto f = advance(10).feedback;
    CHECK(f.held && f.sweep > 0 && f.comingPart == 1 && !f.releaseTitle);
    f = advance(365).feedback;
    CHECK(f.comingPart == 1 && f.sweepColor == gold && std::abs(f.sweep - 0.5f) < 0.001f);
    CHECK(!advance(374).feedback.releaseTitle);
    f = advance(1).feedback;
    CHECK(f.comingPart == 1 && f.tierColor == gold && f.sweep == 0);
    CHECK(f.releaseTitle && std::string(f.releaseTitle) == "Release for Hats");
    CHECK(f.hint && std::string(f.hint) == "Keep holding for Ride");
    CHECK(advance(250).feedback.sweep == 0);
    f = advance(400).feedback;
    CHECK(f.comingPart == 1 && f.sweepColor == teal && std::abs(f.sweep - 0.5f) < 0.001f);
    f = advance(350).feedback;
    CHECK(f.comingPart == 2 && f.tierColor == teal && f.sweepColor == grey);
    CHECK(f.releaseTitle && std::string(f.releaseTitle) == "Release for Ride");
    CHECK(f.hint && std::string(f.hint) == "Keep holding to cancel");
    f = release().feedback;
    CHECK(!f.held && !f.releaseTitle && !f.hint && f.sweep == 0 && f.comingPart == -1);
    CHECK(settledPart() == 2);

    // Wrap through the other parts, then hold past the last one to cancel.
    btNote(p, 12, 127);
    f = advance(1750).feedback;
    CHECK(f.comingPart == 1 && f.tierColor == teal && f.sweepColor == grey);
    CHECK(f.releaseTitle && std::string(f.releaseTitle) == "Release for Hats");
    CHECK(f.hint && std::string(f.hint) == "Keep holding to cancel");
    CHECK(advance(999).feedback.sweep > 0.99f);
    f = advance(1).feedback;
    CHECK(f.releaseTitle && std::string(f.releaseTitle) == "Cancel");
    CHECK(f.hint && std::string(f.hint) == "Release to stay on Ride");
    CHECK(f.tierColor == grey && f.comingPart == -1 && f.sweep == 0);
    CHECK(advance(1500).feedback.tierColor == grey);
    s = release();
    CHECK(s.state == 2 && s.part == 2);
    btNote(p, 12, 127);
    advance(100);
    s = release();
    CHECK(s.state == 3 && s.feedback.canMove); // A tap after cancel still plays a fill.
    CHECK(settledPart() == 2);

    // The same hold at opposite tempo limits selects different destinations.
    btTempo(p, 220);
    advance(1000);
    btNote(p, 12, 127);
    CHECK(advance(1599).feedback.comingPart == 0);
    CHECK(advance(1).feedback.comingPart == 1);
    release();
    CHECK(settledPart() == 1);
    btTempo(p, 85);
    advance(1000);
    btNote(p, 12, 127);
    CHECK(advance(1600).feedback.comingPart == 2);
    CHECK(advance(349).feedback.comingPart == 2);
    CHECK(advance(1).feedback.comingPart == 0);
    release();
    CHECK(settledPart() == 0);

    btNote(p, 20, 127);
    CHECK(advance(10).state == 0);
    CHECK(btLoad(p, "Disco.json", false));
    f = advance(10).feedback;
    CHECK(f.holdLegend && std::string(f.holdLegend) == "Next part");
    btNote(p, 14, 127);
    advance(10);
    btNote(p, 12, 127);
    f = advance(750).feedback;
    CHECK(f.comingPart == 1 && f.sweepColor == grey);
    release();
    CHECK(settledPart() == 1);

    btNote(p, 20, 127);
    CHECK(advance(10).state == 0);
    CHECK(btLoad(p, singlePart, true));
    CHECK(advance(10).count == 1);
    btNote(p, 14, 127);
    advance(10);
    btNote(p, 12, 127);
    f = advance(3000).feedback;
    CHECK(!f.canMove && !f.holdLegend && !f.releaseTitle && f.sweep == 0 && f.comingPart == -1);
    CHECK(release().state == 3);
    btNote(p, 12, 127);
    advance(100);
    CHECK(release().state == 5); // Ordinary double taps still trigger the ending.
    CHECK(!advance(10).feedback.canMove);
    return 0;
}

static int testImport(const char* kits)
{
    namespace fs = std::filesystem;
    std::unique_ptr<BTPlayer, decltype(&btDestroy)> owner(btCreate(), btDestroy);
    auto* p = owner.get();
    CHECK(p);
    fs::path sample;
    for (const auto& entry : fs::recursive_directory_iterator(kits)) {
        if (entry.path().extension() == ".flac") {
            sample = entry.path();

            break;
        }
    }
    CHECK(!sample.empty());
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::temp_directory_path() / ("batteur-import-" + std::to_string(stamp));
    CHECK(fs::create_directory(root));
    struct Import {
        fs::path source, local;
        int copies = 0;
    } files { root / "source", root / "local" };
    fs::create_directories(files.source / "Instruments");
    fs::create_directories(files.source / "Samples");
    fs::copy_file(sample, files.source / "Samples/one.flac");
    std::ofstream(files.source / "Instruments/Kit.sfz") << "#include \"regions.inc\"\n";
    std::ofstream(files.source / "Instruments/regions.inc")
        << "<region> key=36 sample=../Samples/one.flac\n";
    std::ofstream(files.source / "unused.txt") << "unrelated";
    auto copy = [](void* context, const char* path) {
        auto& files = *static_cast<Import*>(context);
        ++files.copies;
        if (!fs::is_regular_file(files.source / path))
            return false;

        fs::create_directories((files.local / path).parent_path());
        return fs::copy_file(files.source / path, files.local / path);
    };
    CHECK(btImportedKit(p, files.local.c_str(), "Instruments/Kit.sfz", copy, &files));
    CHECK(files.copies == 3 && !fs::exists(files.local / "unused.txt"));
    fs::remove_all(files.source);
    CHECK(btImportedKit(p, files.local.c_str(), "Instruments/Kit.sfz", nullptr, nullptr));
    std::ofstream(files.local / "partial.sfz")
        << "<region> key=37 sample=*sine\n<region> key=36 sample=missing.flac\n";
    CHECK(!btImportedKit(p, files.local.c_str(), "partial.sfz", nullptr, nullptr));
    CHECK(!btImportedKit(p, files.local.c_str(), "../outside.sfz", copy, &files));
    CHECK(!btImportedKit(p, files.local.c_str(), "/outside.sfz", copy, &files));
    CHECK(files.copies == 3);
    // A failed import must leave the playable kit intact.
    btNote(p, 36, 127);
    float left[256], right[256], peak = 0;
    for (int i = 0; i < 80; ++i) {
        btRender(p, left, right, 256);
        for (auto v : left)
            peak = std::max(peak, std::abs(v));
    }
    CHECK(peak > 0.0001f);
    std::ofstream(files.local / "single.sfz") << "<region> key=36 sample=*sine\n";
    CHECK(btImportedKit(p, files.local.c_str(), "single.sfz", nullptr, nullptr));
    owner.reset();
    fs::remove_all(root);
    return 0;
}

static int testFeel()
{
    std::unique_ptr<BTPlayer, decltype(&btDestroy)> owner(btCreate(), btDestroy);
    auto* p = owner.get();
    CHECK(p);
    struct Dots {
        int hollow = 0, faint = 0, all = 0;
        float reach = 0, size = 0;
    };
    auto dotsWith = [&](float busyness, float intensity, float tightness) {
        btFeel(p, busyness, intensity, tightness);
        btPoll(p);
        Dots dots;
        BTDot dot;
        for (; btDot(p, dots.all, &dot); ++dots.all) {
            dots.hollow += dot.hollow;
            dots.faint += dot.opacity < 0.2f;
            dots.reach += dot.reachEnd - dot.reachStart;
            dots.size += dot.radius;
        }
        return dots;
    };
    float left[480], right[480];
    btRender(p, left, right, 480);
    const auto written = dotsWith(0, 0, 0);
    CHECK(written.all > 0 && written.hollow == 0 && written.faint == 0);
    CHECK(dotsWith(1, 0, 0).hollow > 0);
    CHECK(dotsWith(-1, 0, 0).faint > 0);
    CHECK(dotsWith(0, 1, 0).size > written.size && dotsWith(0, -1, 0).size < written.size);
    CHECK(written.reach > 0 && dotsWith(0, 0, -1).reach > 2 * written.reach && dotsWith(0, 0, 1).reach == 0);

    // The hits that play follow it as well.
    auto hitsWith = [&](float busyness) {
        btFeel(p, busyness, 0, 0);
        btNote(p, 14, 127);
        int hits = 0;
        BTNote note;
        for (int i = 0; i < 400; ++i) {
            btRender(p, left, right, 480);
            while (btOutput(p, &note))
                hits += note.velocity > 0;
        }
        btNote(p, 20, 127);
        btRender(p, left, right, 480);
        while (btOutput(p, &note)) { }
        return hits;
    };
    const int hits = hitsWith(0);
    CHECK(hits > 0 && hitsWith(1) > hits && hitsWith(-1) < hits);
    return 0;
}

int main(int argc, char** argv)
{
    CHECK(argc == 3);
    CHECK(testImport(argv[1]) == 0);
    CHECK(testHolds(argv[2]) == 0);
    CHECK(testFeel() == 0);
    std::unique_ptr<BTPlayer, decltype(&btDestroy)> owner(btCreate(), btDestroy);
    auto* p = owner.get();
    CHECK(p && btCount() >= 16);
    float left[513], right[513];
    auto render = [&] {
        btRender(p, left, right, 513);
        return btPoll(p);
    };
    CHECK(render().state == 0);
    for (int i = 0; i < btCount(); ++i) {
        auto b = btBeat(i);
        CHECK(btLoad(p, b.id, false));
        auto s = render();
        CHECK(s.id == std::string(b.id) && s.count > 0 && btPart(p, 0));
        CHECK(s.numerator == b.numerator && s.denominator == b.denominator);
        CHECK(std::abs(s.tempo - b.bpm) < 0.1f);
        btNote(p, 14, 127);
        CHECK(render().state == 2);
        btNote(p, 20, 127);
        CHECK(render().state == 0);
    }
    CHECK(btLoad(p, "Rock.json", false));
    render();
    CHECK(!render().tempoCustomized);
    btTempo(p, 135);
    CHECK(render().tempoCustomized);
    btTempo(p, 0);
    CHECK(!render().tempoCustomized);
    btNote(p, 14, 127);
    CHECK(render().state == 2);
    btNote(p, 20, 127);
    CHECK(render().state == 0);
    BTDot dot;
    CHECK(btDot(p, 0, &dot) && dot.radius > 0 && !dot.hollow);
    int kits = 0;
    for (const auto& entry : std::filesystem::directory_iterator(argv[1])) {
        if (entry.path().extension() != ".sfz")
            continue;

        CHECK(btKit(p, entry.path().c_str()));
        btNote(p, 14, 127);
        btTempo(p, 143);
        float peak = 0;
        for (int j = 0; j < 94; ++j) {
            auto s = render();
            CHECK(s.state != 0 && std::abs(s.tempo - 143) < 0.1);
            for (int i = 0; i < 513; ++i) {
                CHECK(std::isfinite(left[i]) && std::isfinite(right[i]));
                peak = std::max({ peak, std::abs(left[i]), std::abs(right[i]) });
            }
        }
        CHECK(peak > 0.001f && btDot(p, 0, &dot) && dot.phase >= 0 && dot.phase < 1);
        BTNote event;
        bool on = false;
        while (btOutput(p, &event))
            on |= event.velocity > 0;
        CHECK(on);
        CHECK(btLoad(p, "Pop.json", false));
        CHECK(std::string(render().pending) == "Pop.json");
        btCancel(p);
        CHECK(std::string(render().pending).empty());
        CHECK(btLoad(p, "Pop.json", false));
        for (int j = 0; j < 180; ++j)
            render();
        CHECK(std::string(render().id) == "Pop.json");
        btNote(p, 20, 127);
        CHECK(render().state == 0);
        CHECK(btLoad(p, "Rock.json", false));
        render();
        ++kits;
    }
    CHECK(kits == 4);
    std::printf("%d bundled beats and %d kits passed\n", btCount(), kits);
}
