#pragma once

#include <stdbool.h>
#include <stdint.h>

#if defined BATTEUR_EXPORT_SYMBOLS
  #if defined _WIN32
    #define BATTEUR_EXPORTED_API __declspec(dllexport)
  #else
    #define BATTEUR_EXPORTED_API __attribute__ ((visibility ("default")))
  #endif
#else
  #define BATTEUR_EXPORTED_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct batteur_beat_t batteur_beat_t;
typedef struct batteur_player_t batteur_player_t;
typedef void (*batteur_note_cb_t)(int delay, uint8_t number, float value, void* cbdata);
typedef enum { 
  BATTEUR_STOPPED = 0,
  BATTEUR_INTRO,
  BATTEUR_PLAYING,
  BATTEUR_FILL_IN,
  BATTEUR_NEXT,
  BATTEUR_ENDING
} batteur_status_t;

BATTEUR_EXPORTED_API  batteur_beat_t* batteur_load_beat(const char* filename);
BATTEUR_EXPORTED_API  batteur_beat_t* batteur_load_beat_from_string(const char* filename, const char* string);
BATTEUR_EXPORTED_API  void batteur_free_beat(batteur_beat_t* beat);
BATTEUR_EXPORTED_API  const char* batteur_get_beat_name(batteur_beat_t* beat);
/* These return an empty string if the beat does not have the information */
BATTEUR_EXPORTED_API  const char* batteur_get_beat_author(batteur_beat_t* beat);
BATTEUR_EXPORTED_API  const char* batteur_get_beat_license(batteur_beat_t* beat);
BATTEUR_EXPORTED_API  const char* batteur_get_beat_source(batteur_beat_t* beat);
BATTEUR_EXPORTED_API  const char* batteur_get_beat_comment(batteur_beat_t* beat);
BATTEUR_EXPORTED_API  const char* batteur_get_part_name(batteur_beat_t* beat, int part_index);
BATTEUR_EXPORTED_API  int batteur_get_total_parts(batteur_beat_t* beat);
BATTEUR_EXPORTED_API  int batteur_get_total_fills(batteur_beat_t* beat, int part_index);
/* Returns false and leaves the outputs untouched if the part has no accent */
BATTEUR_EXPORTED_API  bool batteur_get_part_accent(batteur_beat_t* beat, int part_index, uint8_t* number, float* velocity);
/** A hit of the main loop of a part, or one that the busyness can add to it */
typedef struct {
  double position; /* In quarters from the start of the loop */
  uint8_t number;
  float velocity; /* As written */
  float busyness; /* It plays from this busyness of the player up. Up to 0, it is written in the beat. */
  double fastest_tempo; /* It plays up to this tempo, in bpm. Infinite if it is written in the beat. */
  float accent; /* How much the intensity leans on it, from 0 to 1 */
  float tight_velocity; /* At the highest tightness */
  double loose_shift; /* How far from its position it can play at the lowest tightness, in quarters */
} batteur_loop_note_t;
/* How many bars the main loop of a part lasts, with the silent ones at its end. 0 if there is no such part. */
BATTEUR_EXPORTED_API  int batteur_get_loop_bars(batteur_beat_t* beat, int part_index);
BATTEUR_EXPORTED_API  int batteur_get_total_loop_notes(batteur_beat_t* beat, int part_index);
/* Returns false and leaves the note untouched if there is no such note */
BATTEUR_EXPORTED_API  bool batteur_get_loop_note(batteur_beat_t* beat, int part_index, int note_index, batteur_loop_note_t* note);
BATTEUR_EXPORTED_API  int batteur_get_time_numerator(batteur_beat_t* beat);
BATTEUR_EXPORTED_API  int batteur_get_time_denominator(batteur_beat_t* beat);

BATTEUR_EXPORTED_API  batteur_player_t* batteur_new();
BATTEUR_EXPORTED_API  void batteur_free(batteur_player_t* player);
BATTEUR_EXPORTED_API  bool batteur_load(batteur_player_t* player, batteur_beat_t* beat);
BATTEUR_EXPORTED_API  void batteur_set_sample_rate(batteur_player_t* player, double sample_rate);
BATTEUR_EXPORTED_API  void batteur_note_cb(batteur_player_t* player, batteur_note_cb_t callback, void* cbdata);
BATTEUR_EXPORTED_API  void batteur_set_tempo(batteur_player_t* player, double bpm);
BATTEUR_EXPORTED_API  double batteur_get_tempo(batteur_player_t* player);
/**
 * How much the drummer plays in the main loop of the parts, from -1 for the bare
 * pulse to 1 for ghost notes, kicks and cymbals in between. The hits that come and go
 * depend on the beat, and 0 plays it as written. At a fast tempo, the hits that a drummer
 * could not play are left out. Going down also takes the finest hits out of the fills, the
 * transitions and the break.
 */
BATTEUR_EXPORTED_API  void batteur_set_busyness(batteur_player_t* player, float busyness);
BATTEUR_EXPORTED_API  float batteur_get_busyness(batteur_player_t* player);
/**
 * How hard the drummer hits, from -1 for a soft touch to 1. Going up leans on the accents,
 * such as the backbeat, and keeps the ghost notes behind. The fills follow too, and 0 plays
 * the velocities as written.
 */
BATTEUR_EXPORTED_API  void batteur_set_intensity(batteur_player_t* player, float intensity);
BATTEUR_EXPORTED_API  float batteur_get_intensity(batteur_player_t* player);
/* What the intensity does to the velocity of an accent, for the ones that the host plays */
BATTEUR_EXPORTED_API  float batteur_get_accent_velocity(batteur_player_t* player, float velocity);
/**
 * How regular the drummer is, from -1 for loose to 1 for tight. Going down moves the hits
 * around and varies their velocities, differently each time the loop plays, while the
 * first beat, the backbeat and the kicks on the beats stay in place. Going up brings the
 * hits to the grid of the beat, with its swing, and evens their velocities out. The fills
 * follow too, and 0 plays the beat as written.
 */
BATTEUR_EXPORTED_API  void batteur_set_tightness(batteur_player_t* player, float tightness);
BATTEUR_EXPORTED_API  float batteur_get_tightness(batteur_player_t* player);
BATTEUR_EXPORTED_API  batteur_beat_t* batteur_get_current_beat(batteur_player_t* player);
BATTEUR_EXPORTED_API  void batteur_tick(batteur_player_t* player, int sample_count);
BATTEUR_EXPORTED_API  void batteur_fill_in(batteur_player_t* player);
BATTEUR_EXPORTED_API  void batteur_break(batteur_player_t* player);
BATTEUR_EXPORTED_API  void batteur_next(batteur_player_t* player);
/** Move to the previous part, wrapping from the first part to the last. */
BATTEUR_EXPORTED_API  void batteur_previous(batteur_player_t* player);
/**
 * Move to the given 0-based part index via the current part's transition.
 * Out-of-range indices are ignored. Selecting the current part plays its
 * transition and restarts it.
 */
BATTEUR_EXPORTED_API  void batteur_go_to_part(batteur_player_t* player, int part_index);
BATTEUR_EXPORTED_API  void batteur_stop(batteur_player_t* player);
BATTEUR_EXPORTED_API  void batteur_start(batteur_player_t* player);
/** Start with the first part, such as to go on from another beat. */
BATTEUR_EXPORTED_API  void batteur_start_without_intro(batteur_player_t* player);
BATTEUR_EXPORTED_API  void batteur_all_off(batteur_player_t* player);
BATTEUR_EXPORTED_API  bool batteur_playing(batteur_player_t* player);
BATTEUR_EXPORTED_API  batteur_status_t batteur_get_status(batteur_player_t* player);
BATTEUR_EXPORTED_API  double batteur_get_bar_position(batteur_player_t* player);
/** In quarters from the start of the loop, fill, intro or other sequence that plays */
BATTEUR_EXPORTED_API  double batteur_get_sequence_position(batteur_player_t* player);
BATTEUR_EXPORTED_API  int batteur_get_part_index(batteur_player_t* player);
/** The index of the fill that plays, or of the next one to play outside of a fill. */
BATTEUR_EXPORTED_API  int batteur_get_fill_index(batteur_player_t* player);

#ifdef __cplusplus
}
#endif
