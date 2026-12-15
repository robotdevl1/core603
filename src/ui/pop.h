// The little "pop" when a game's logo, just made on this machine, appears
// on the menu (the first start). Made in code, no sound file: a short sine
// whose pitch rises 700 -> 2200 Hz in 30 ms, a 2 ms attack and a 15 ms
// fade, with a 1.5 ms click of noise at its start (TECHNICAL 10c "The logo's pop").
#pragma once

namespace ui {
// plays the pop on its own audio stream (opened on the first call);
// gain 0..1 (the settings' volume)
void play_pop(float gain);
}
