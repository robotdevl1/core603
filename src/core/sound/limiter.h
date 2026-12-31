// The player's volume above 100 (docs/TECHNICAL.md 6 "Volume above 100"):
// the sound made louder with its peaks held under full scale, so that a loud
// moment is turned down for an instant instead of clipped. Both sides get the
// same gain (the picture between the speakers does not move). It hears LOOK
// frames ahead: the output is that much later (2 ms), at every gain.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace m3 {

class Limiter {
public:
    static constexpr int LOOK = 88;              // frames heard ahead: the gain comes down over these
    static constexpr double RELEASE_S = 0.15;    // and goes back up this slowly
    explicit Limiter(int rate = 44100) : release(1.0 - std::exp(-1.0 / (RELEASE_S * rate))) { reset(); }

    // as after silence
    void reset() {
        wait.fill({0, 0});
        need.fill(1.0);
        held.fill(1.0);
        level = 1.0;
        at = 0;
    }

    // interleaved stereo, `gain` times as loud, in place; 1 or less: only scaled
    void run(std::vector<int16_t>& v, float gain) {
        for (size_t i = 0; i + 1 < v.size(); i += 2) {
            const double l = double(v[i]) * gain, r = double(v[i + 1]) * gain, peak = std::max(std::fabs(l), std::fabs(r));
            // the gain each frame needs; the least of the window; released slowly; averaged over the
            // window: every term of a frame's average is at most what that frame needs
            need[at] = gain > 1.0f && peak > FULL ? FULL / peak : 1.0;
            const double least = *std::min_element(need.begin(), need.end());
            level = std::min(least, level + (1.0 - level) * release);
            held[at] = level;
            double sum = 0;
            for (double h : held) sum += h;
            const double g = sum / double(held.size());
            wait[at] = {l, r};
            at = (at + 1) % wait.size();         // now the oldest: LOOK frames ago
            v[i] = put(wait[at][0] * g);
            v[i + 1] = put(wait[at][1] * g);
        }
    }

private:
    static constexpr double FULL = 32767.0;
    static int16_t put(double x) { return int16_t(std::clamp(std::lround(x), -32768l, 32767l)); }
    std::array<std::array<double, 2>, LOOK + 1> wait;
    std::array<double, LOOK + 1> need, held;
    double level = 1.0, release;
    size_t at = 0;
};

}  // namespace m3
