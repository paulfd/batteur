/* Minimal example: load a beat description, play it for a while, and print
 * every note event the engine produces. Build and run:
 *
 *   cmake -S examples -B build-example -DCMAKE_PREFIX_PATH=<batteur install prefix>
 *   cmake --build build-example
 *   ./build-example/batteur-example /path/to/beat.json 4.0
 */
#include <batteur.h>
#include <stdio.h>
#include <stdlib.h>

static void on_note(int delay, uint8_t number, float value, void* cbdata)
{
    (void)delay;
    (void)cbdata;
    printf("note %3u  value %.2f\n", number, value);
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s BEAT_JSON [seconds]\n", argv[0]);
        return 2;
    }
    const double seconds = argc > 2 ? atof(argv[2]) : 4.0;
    const double sampleRate = 48000.0;

    batteur_beat_t* beat = batteur_load_beat(argv[1]);
    if (!beat) {
        fprintf(stderr, "failed to load beat '%s'\n", argv[1]);
        return 1;
    }
    printf("loaded beat '%s' (%d parts)\n",
        batteur_get_beat_name(beat), batteur_get_total_parts(beat));

    batteur_player_t* player = batteur_new();
    batteur_set_sample_rate(player, sampleRate);
    batteur_note_cb(player, on_note, NULL);
    if (!batteur_load(player, beat)) {
        fprintf(stderr, "failed to load beat into player\n");
        batteur_free(player);
        batteur_free_beat(beat);
        return 1;
    }
    printf("playing at bpm %.1f\n", batteur_get_tempo(player));

    batteur_start(player);
    const int blockSize = 64;
    const int totalBlocks = (int)(seconds * sampleRate / blockSize);
    for (int i = 0; i < totalBlocks; ++i)
        batteur_tick(player, blockSize);
    batteur_stop(player);

    batteur_free(player);
    batteur_free_beat(beat);
    return 0;
}
