// A game on the core's headless tool (core split step 6c; TECHNICAL 18):
// app::headless is cab603_headless's body (src/core/tools/headless.cpp), the
// board with no window for tests and studies; a game's part of it is its
// HeadlessGame (GameModule::headless()). Each hook runs once, per frame or
// per picture, in the order the tool always had (so recorded runs stay
// byte-equal). Our code (MIT).
#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace m3 { class Model3; struct Scene; class VkRenderer; }
namespace ui { struct LogoBoard; }

namespace app {

class GameModule;

class HeadlessGame {
public:
    virtual ~HeadlessGame() = default;
    virtual std::string usage() const { return ""; }    // its options' lines, for the usage
    // a game's option (next(): its value): false, not the game's
    virtual bool arg(const std::string&, const std::function<std::string()>&) { return false; }
    // after the options: a job of the game's own in place of a run (the
    // program's exit code), or -1: the run goes on (out: --out's folder)
    virtual int job(const std::string& out) { (void)out; return -1; }
    // the board's settings poked (debug switches) and anything else before
    // power-on (a link gathered): false, the run stops (said why)
    virtual bool before_power(m3::Model3&) { return true; }
    // before the renderer starts (it may be unused): the game's packs loaded
    // into the scenes and the renderer's graft sheets; false, the run stops
    virtual bool start(m3::Model3&, m3::VkRenderer&, m3::Scene& scene, m3::Scene& prev) { (void)scene; (void)prev; return true; }
    // a --press name active this frame, asked before the core's names: true,
    // the game took it (its effect may wait for inputs(), called next)
    virtual bool press(m3::Model3&, const std::string& name) { (void)name; return false; }
    virtual void inputs(m3::Model3&) {}                 // after the scripted presses, before the frame
    virtual void after_frame(m3::Model3&) {}            // after run_frame
    virtual void scene(m3::Model3&, m3::Scene&) {}      // a new 3D scene, before it is built
    virtual void from_3d(m3::Model3&, m3::Scene&) {}    // --from-3d: the scene of a .pic, before it is built
    // a --gpu shot: the below layer after the game's tiles; a layer over all (or null)
    virtual void below(m3::Model3&, const m3::Scene&, uint32_t* px, int width) { (void)px; (void)width; }
    virtual const uint32_t* overlay(m3::Model3&, int width) { (void)width; return nullptr; }
    virtual ui::LogoBoard logo_board() = 0;             // --arcade-pieces: the logo run's board
};

// cab603_headless: the board run with no window (headless.cpp)
int headless(GameModule& game, int argc, char** argv);

} // namespace app
