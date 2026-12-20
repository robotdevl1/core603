// The fonts built into the program (assets/fonts: Outfit, SIL OFL 1.1),
// embedded at build time by tools/embed.cmake.
#pragma once
#include <cstddef>
extern "C" {
extern const unsigned char font_outfit_light[], font_outfit_regular[], font_outfit_semibold[], font_outfit_bold[];
extern const size_t font_outfit_light_size, font_outfit_regular_size, font_outfit_semibold_size, font_outfit_bold_size;
}
