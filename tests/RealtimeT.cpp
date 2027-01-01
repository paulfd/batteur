// The audio thread must never allocate memory
#include "batteur.h"
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <new>
#include <string>

namespace {

thread_local int allocations { 0 };

}

void* operator new(std::size_t size)
{
    ++allocations;
    if (void* memory = std::malloc(size > 0 ? size : 1))
        return memory;

    throw std::bad_alloc {};
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

TEST_CASE("[Realtime] Nothing is allocated while playing, whatever the beat holds")
{
    // All the drums of a kit, several times each and a bit late, which a tight beat plays early
    std::string notes = "[0, 8, 36, 0.8]";
    for (const double time : { 1.03, 1.05, 2.03, 2.05, 3.03, 3.05 }) {
        for (int copy = 0; copy < 5; ++copy) {
            for (int number = 0; number < 128; ++number)
                notes += ", [" + std::to_string(time) + ", 8, " + std::to_string(number) + ", 0.8]";
        }
    }
    const std::string json = R"({ "name": "Test", "bpm": 120, "parts": [ { "sequence": { "notes": [)" + notes + "] } } ] }";
    auto* beat = batteur_load_beat_from_string("test.json", json.c_str());
    REQUIRE( beat );
    for (const float tightness : { -1.0f, 0.0f, 1.0f }) {
        for (const int blockSize : { 64, 1024, 1 << 20 }) {
            CAPTURE( tightness, blockSize );
            auto* player = batteur_new();
            int held[128] {};
            int hits { 0 };
            struct Counts { int* held; int* hits; } counts { held, &hits };
            batteur_note_cb(player, [](int, uint8_t number, float value, void* data) {
                auto& counts = *static_cast<Counts*>(data);
                counts.held[number] += value > 0.0f ? 1 : -1;
                *counts.hits += value > 0.0f ? 1 : 0;
            }, &counts);
            batteur_load(player, beat);
            batteur_set_tightness(player, tightness);
            batteur_start(player);
            const int before = allocations;
            for (int now = 0; now < 1000000; now += blockSize)
                batteur_tick(player, blockSize);

            batteur_stop(player);
            for (int now = 0; now < 1000000; now += blockSize)
                batteur_tick(player, blockSize);

            CHECK( allocations == before );
            CHECK( hits > 128 * 3 );
            // What does not fit is left out with its release
            CHECK( batteur_get_status(player) == BATTEUR_STOPPED );
            for (const int count : held)
                REQUIRE( count == 0 );

            batteur_free(player);
        }
    }
    batteur_free_beat(beat);
}
