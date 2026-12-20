// Everything the window makes from the player's ROMs after the import, in one
// go (TECHNICAL 16, "One preparing step"): each game's logo, Battle on the
// Edge's dome, and (once the player accepts them) Scud Race's course pictures
// and five scenery packs. Jobs run side by side on threads of their own
// (the packs on SceneryPacks' makers); the PREPARE screen shows them, and
// the player may go on while they finish in the background.
#pragma once
#include "logo.h"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace m3 { class SceneryPacks; }

namespace ui {

class Preparer {
public:
    enum State : int { WAITING, MAKING, DONE, FAILED };
    // a row of the PREPARE screen
    struct Row { std::string name, state; bool done = false; };

    // data_root: data/ (data/<set>/ each game's ROMs); packs: Scud's (made
    // there, the Preparer only shows them)
    Preparer(std::string data_root, m3::SceneryPacks& packs) : root_(std::move(data_root)), packs_(packs) {}

    // what is not made yet for these games (cheap: files looked at)
    bool logo_missing(const std::string& set) const;
    bool scud_missing() const;
    // a job for each missing thing of these games (once each per run);
    // scud: Scud Race's courses too (the Courses option accepted)
    void add(const std::vector<std::string>& sets, bool scud);
    // the game about to start: its logo run goes first, the other jobs wait
    // until its font and title picture are written (the loading screen ends sooner)
    std::string first;

    // the jobs shown: rows, and whether any is still under way
    std::vector<Row> rows();
    bool busy();
    int count();          // jobs shown
    int done_count();     // of them, ended (made or failed)
    // the jobs being made now, by name ("; " between), or empty: for the
    // slow-play report and the state dump (a dome made beside a race is slow)
    std::string making();
    float progress();     // all of them, 0..1
    // the games whose logo run (with their font and title picture) is not over yet
    std::vector<std::string> logos_making();
    float pieces_progress(const std::string& set);   // that game's way to its font and title picture, 0..1
    // a game whose font and title picture were just written (before its
    // logo: the menus' look can load them now), or empty
    std::string take_pieces();

    // a logo run to its title frame, for the main thread to finish (Daytona
    // 2's captured on the window's renderer) and write: logo_written after
    // (made_extras: the font and the title picture written by the job, for the window to load)
    struct Logo { std::string set; LogoSource src; bool made_extras = false; };
    std::shared_ptr<Logo> take_logo();
    void logo_written(const std::string& set, bool ok);

    // set by the dome's job: the pack loaded (dome_load) or failed
    std::function<bool(std::string& err)> dome_load;   // the pack loaded from cache/ (false: not made)
    std::function<void()> dome_ready;                  // loaded: the renderer may use it
    std::string dome_set = "daytona2";

    // Scud's course pictures written (the main thread loads them)
    std::atomic<bool> pictures_new{false};

private:
    struct Job {
        std::string name, key;
        std::atomic<int> state{WAITING};
        std::atomic<float> progress{0};
        bool pieces_done = false;   // a logo job: its font and title picture written (m_ held)
        std::atomic<float> pieces_progress{0};   // a logo job: the way to them, 0..1
    };
    Job* job(const std::string& key, const std::string& name);   // with m_ held: null when there already
    void run_logo(Job* j, std::string set);
    void run_dome(Job* j);
    void wait_first();   // (on a job's thread) until the first game's pieces are out, or its run ended

    std::string root_;
    m3::SceneryPacks& packs_;
    std::mutex m_;
    std::vector<std::unique_ptr<Job>> jobs_;
    bool scud_ = false;            // the packs' rows shown
    std::vector<std::shared_ptr<Logo>> logos_;   // run, for the main thread
    std::vector<std::string> pieces_;            // games whose font and title picture are written (take_pieces)
};

} // namespace ui
