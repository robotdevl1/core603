// The games' arcade looks (arcade_look.h). Our code (MIT).
#include "arcade_look.h"
#include <map>

namespace ui {

namespace {
std::map<std::string, ArcadeLook>& looks() { static std::map<std::string, ArcadeLook> m; return m; }
}

void set_arcade_look(const std::string& set, const ArcadeLook& look) { looks()[set] = look; }

const ArcadeLook& arcade_look(const std::string& set) {
    static const ArcadeLook none;
    auto it = looks().find(set);
    return it == looks().end() ? none : it->second;
}

} // namespace ui
