#pragma once
#include "batteur.h"
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

/**
 * Plays beats through the C API, and draws what is pressed and heard as text.
 *
 * A character is an eighth note, `.` is a silence, and `|` separates the bars.
 * Every hit has its own letter or digit, so that a drawing tells both which hit
 * is played and when:
 *
 *     const auto beat = Beat().part("A.B.C.D.").fill(wholeBars("1.2.3.4."));
 *     CHECK( play(beat, "S.F.....|........")
 *                    == "A.B.3.4.|A.B.C.D." );
 *
 * Here the fill is asked for right after the second beat of the first bar: its hits
 * 3 and 4 replace C and D, then the main loop is back.
 *
 * The buttons are:
 *     S  batteur_start      F  batteur_fill_in    N  batteur_next
 *     E  batteur_stop, which plays the ending     B  batteur_break
 *     X  batteur_all_off
 *
 * Start is pressed right at the beginning of its column, and the others in the
 * middle of theirs: a hit in the same column has already been played. In 4/4, the
 * last column of a bar is the only one where a press is "late", within the last
 * 0.7 quarter of the bar.
 */
namespace batteur_test {

struct Hit {
    double time; // in quarters
    char note; // also its MIDI note number
    float velocity { 0.8f };
    double duration { 0.25 };
};

/// The content of an intro, main loop, fill, transition, break or ending
struct Pattern {
    Pattern(const char* drawing);
    /// For the hits that do not fall on an eighth note
    Pattern(std::initializer_list<Hit> hits);

    std::vector<Hit> hits;
    unsigned bars { 0 };
};

/// A pattern with an explicit length ("bars" in the beat files). Without it, a
/// pattern is only known to last until the end of the bar of its last hit.
Pattern wholeBars(const char* drawing);

/// Describes a beat, in 4/4 and at 120 bpm unless told otherwise. Fills and
/// transitions are the ones of the last part added.
class Beat {
public:
    Beat& meter(int numerator, int denominator);
    Beat& tempo(double bpm);
    Beat& intro(const Pattern& pattern);
    Beat& ending(const Pattern& pattern);
    Beat& breakFill(const Pattern& pattern);
    Beat& part(const Pattern& loop);
    Beat& fill(const Pattern& pattern);
    Beat& transition(const Pattern& pattern);

    /// The beat file, as given to batteur_load_beat_from_string()
    std::string json() const;
    double quartersPerBar() const { return numerator * 4.0 / denominator; }

private:
    struct Part {
        Pattern loop;
        std::vector<Pattern> fills;
        std::vector<Pattern> transition;
    };
    int numerator { 4 };
    int denominator { 4 };
    double bpm { 120.0 };
    std::vector<Pattern> introPattern, endingPattern, breakPattern; // Empty or single
    std::vector<Part> parts;
};

struct Settings {
    int blockSize { 256 };
    double sampleRate { 48000.0 };
    double bpm { 0.0 }; // 0 to keep the one of the beat
};

/// A player with a loaded beat, recording what it plays. To use directly when a
/// drawing is not precise enough.
class Session {
public:
    explicit Session(const Beat& beat, Settings settings = {});

    void press(char button);
    /// Play up to a time in quarters since the session was created
    void playUntil(double quarters);

    struct Event {
        double time; // in quarters
        char note;
        float velocity; // 0 for the end of a note
    };
    const std::vector<Event>& events() const { return recorded; }
    /// Events without the note ends
    std::vector<Event> hits() const;
    /// When a note is hit, rounded to a thousandth of a quarter
    std::vector<double> timesOf(char note) const;

    batteur_player_t* player() const { return playerHandle.get(); }
    batteur_beat_t* beat() const { return beatHandle.get(); }

private:
    static void onNote(int delay, uint8_t number, float velocity, void* data);

    struct Free {
        void operator()(batteur_beat_t* beat) const { batteur_free_beat(beat); }
        void operator()(batteur_player_t* player) const { batteur_free(player); }
    };
    std::unique_ptr<batteur_beat_t, Free> beatHandle;
    std::unique_ptr<batteur_player_t, Free> playerHandle;
    std::vector<Event> recorded;
    Settings settings;
    double samplesPerQuarter;
    long long samplesPlayed { 0 };
    int currentBlock { 0 };
    std::string misplacedEvent; // Empty if there is none
};

/// Press the drawn buttons, and draw what is heard. This is checked to be the
/// same whatever the audio block size, the sample rate and the tempo. Hits heard
/// at the same time are drawn on several lines, see together().
std::string play(const Beat& beat, const std::string& buttons);

/// Same as play() with a single block size, to go through many cases
std::string playOnce(const Beat& beat, const std::string& buttons, Settings settings = {});

/// Press the drawn buttons, and draw the status at the end of each column:
///     -  stopped    I  intro    P  playing    F  fill or break
///     N  moving to the next part              E  ending
std::string statusDuring(const Beat& beat, const std::string& buttons);

/// Drawing of hits heard at the same time: the letters come first, then the digits
std::string together(const std::string& first, const std::string& second);

}
