// Scripted cabinet inputs for test runs (cab603_headless --press).
//   FROM-UNTIL:NAME or FRAME:NAME (held 5 frames), comma separated. Names:
//   coin start test service view (= view1) view1..view4 (buttons), gear1..gear4
//   (the lever held in that gear; nothing: neutral), left right
//   (steering full), gas brake (pedals full), aN=HEX (analog channel N raw),
//   iN=HEX (bits pressed in IN0 or IN2, active low: i2=10 holds IN2 bit 4).
//   A game's own names first (HeadlessGame::press, headless.h).
#pragma once
#include "../board/model3.h"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace m3 {

struct Press { uint64_t from, until; std::string name; };

inline std::vector<Press> parse_presses(const std::string& v) {
    std::vector<Press> out;
    size_t pos = 0;
    while (pos < v.size()) {
        size_t comma = v.find(',', pos); if (comma == std::string::npos) comma = v.size();
        std::string item = v.substr(pos, comma - pos);
        Press p{}; char name[32] = {};
        unsigned long long f0 = 0, f1 = 0;
        if (sscanf(item.c_str(), "%llu-%llu:%31s", &f0, &f1, name) == 3) { p.from = f0; p.until = f1; p.name = name; out.push_back(p); }
        else if (sscanf(item.c_str(), "%llu:%31s", &f0, name) == 2) { p.from = f0; p.until = f0 + 5; p.name = name; out.push_back(p); }
        pos = comma + 1;
    }
    return out;
}

// sets every input of the board for its current frame from the script;
// game: a press of the game's own (true: it took the name), asked first
inline void apply_presses(Model3& b, const std::vector<Press>& presses,
                          const std::function<bool(const std::string&)>& game = {}) {
    Inputs idle;
    b.inputs.in0 = idle.in0; b.inputs.in1 = idle.in1; b.inputs.in2 = idle.in2;
    for (int i = 0; i < 3; i++) b.inputs.analog[i] = idle.analog[i];
    for (auto& p : presses) {
        if (b.frame < p.from || b.frame > p.until) continue;
        if (game && game(p.name)) continue;
        if (p.name == "coin") b.inputs.in0 &= ~0x01;
        else if (p.name == "test") b.inputs.in0 &= ~0x04;
        else if (p.name == "service") b.inputs.in0 &= ~0x08;
        else if (p.name == "start") b.inputs.in0 &= ~0x10;
        else if (p.name == "view") b.inputs.in2 &= ~0x01;
        else if (p.name.size() == 5 && p.name.compare(0, 4, "view") == 0 && p.name[4] >= '1' && p.name[4] <= '4')
            b.inputs.in2 &= uint8_t(~(1u << (p.name[4] - '1')));
        else if (p.name.size() == 5 && p.name.compare(0, 4, "gear") == 0 && p.name[4] >= '1' && p.name[4] <= '4') {
            static const uint8_t bits[4] = {0x50, 0x60, 0x10, 0x20};   // the H gate (TECHNICAL.md 9)
            b.inputs.in2 &= uint8_t(~bits[p.name[4] - '1']);
        }
        else if (p.name == "left") b.inputs.analog[0] = 0x00;
        else if (p.name == "right") b.inputs.analog[0] = 0xff;
        else if (p.name == "gas") b.inputs.analog[1] = 0xff;
        else if (p.name == "brake") b.inputs.analog[2] = 0xff;
        else if (p.name.size() > 3 && p.name[0] == 'a' && p.name[2] == '=') // aN=HEX: channel N raw
            b.inputs.analog[(p.name[1] - '0') & 7] = uint8_t(strtol(p.name.c_str() + 3, nullptr, 16));
        else if (p.name.size() > 3 && p.name[0] == 'i' && p.name[2] == '=') {   // iN=HEX: bits of IN0 / IN2 held
            uint8_t m = uint8_t(strtol(p.name.c_str() + 3, nullptr, 16));
            if (p.name[1] == '0') b.inputs.in0 &= uint8_t(~m); else if (p.name[1] == '2') b.inputs.in2 &= uint8_t(~m);
        }
        else fprintf(stderr, "press: unknown input %s\n", p.name.c_str());
    }
}

} // namespace m3
