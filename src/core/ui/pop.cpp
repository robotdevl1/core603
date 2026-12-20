#include "pop.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ui {

static std::vector<int16_t> make_pop(int rate) {
    const double f0 = 700, f1 = 2200, dur = 0.03, decay = 0.015, click = 0.4;
    const int n = int(rate * (dur + 0.02)), tail = int(rate * 0.05);
    std::vector<double> s(n);
    double ph = 0, peak = 0;
    uint32_t r = 0x2545F491u;
    for (int i = 0; i < n; i++) {
        const double t = double(i) / rate;
        const double f = f0 * std::pow(f1 / f0, std::min(t / dur, 1.0));   // the pitch rises
        ph += 6.283185307179586 * f / rate;
        const double env = std::min(t / 0.002, 1.0) * std::exp(-t / decay);
        r = r * 1664525u + 1013904223u;                                      // the click's noise
        const double noise = (double(r >> 8) / double(1u << 24)) * 2 - 1;
        s[i] = std::sin(ph) * env + noise * 1.7 * std::exp(-t / 0.0015) * click;
        peak = std::max(peak, std::fabs(s[i]));
    }
    std::vector<int16_t> out(size_t(n + tail), 0);
    for (int i = 0; i < n; i++) out[i] = int16_t(std::lround(s[i] * 0.8 / peak * 32767));
    return out;
}

void play_pop(float gain) {
    static SDL_AudioStream* stream = nullptr;
    static std::vector<int16_t> pop;
    static bool tried = false;
    if (!tried) {
        tried = true;
        const SDL_AudioSpec spec{SDL_AUDIO_S16, 1, 44100};
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (stream) { pop = make_pop(spec.freq); SDL_ResumeAudioStreamDevice(stream); }
    }
    if (!stream || gain <= 0) return;
    SDL_SetAudioStreamGain(stream, gain);
    SDL_PutAudioStreamData(stream, pop.data(), int(pop.size() * sizeof(int16_t)));
}

}  // namespace ui
