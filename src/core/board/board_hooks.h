// What a game adds to the board (core split phase 1 step 2; TECHNICAL 18
// "The core split, step 2: board hooks"). The core's Model3 knows no game:
// a game's object, set in Model3::hooks before load(), patches the program,
// says whether the EEPROM holds settings, may change a byte sent to the
// sound boards and adds sound sources of its own. Every call is per load,
// per sound byte or per sound line: never per polygon. A hook is added here
// when something calls it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace m3 {

class Model3;
struct Config;
struct Eeprom93C46;

struct BoardHooks {
    virtual ~BoardHooks() = default;
    // after load() read the ROMs: the program ROM (in memory) patched
    // (not called with M3_NO_PATCH)
    virtual void patch_program(const Config&, std::vector<uint8_t>& crom) { (void)crom; }
    // after load(): where the player's engine lies in the sample ROM (first,
    // end), for its own volume; none = it goes with the effects
    virtual std::vector<std::pair<uint32_t, uint32_t>> engine_samples(const Config&) { return {}; }
    // the same for voices that are too quiet in the game's own mix, and how much louder they are played (1: as the game has them)
    virtual std::vector<std::pair<uint32_t, uint32_t>> voice_samples(const Config&, float& gain) { (void)gain; return {}; }
    // Model3::single_if_new: whether the game has written its settings, and
    // those settings made a single cabinet's
    virtual bool settings_written(const Eeprom93C46&) { return true; }
    virtual void make_single(Eeprom93C46&) {}
    // a byte the main CPU sends the sound boards (last: the two sent
    // before it, as sent); the byte returned is sent
    virtual uint8_t sound_byte(Model3&, uint8_t v, const uint8_t last[2]) { (void)last; return v; }
    // sound sources of the game's own, on the sound thread: a line's n
    // stereo samples added into out from sample `first` (out[first * 2]).
    // add_music after the music boards, add_effects after that
    virtual void add_music(Model3&, int line, int n, std::vector<int16_t>& out, size_t first) { (void)line; (void)n; (void)out; (void)first; }
    virtual void add_effects(Model3&, int n, std::vector<int16_t>& out, size_t first) { (void)n; (void)out; (void)first; }
};

} // namespace m3
