// Everything the window makes from the player's ROMs after the import, in one
// go (TECHNICAL 16, "One preparing step"): each game's logo (with the arcade
// look's font and title picture: the core's own job), and what the game
// registers (PrepareJob, PrepareGroup: Cab603's are the dome, Scud Race's
// course pictures and its five scenery packs, src/games/cab_prepare.*).
// Jobs run side by side on threads of their own; the PREPARE screen shows
// them, and the player may go on while they finish in the background.
#pragma once
#include "logo.h"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ui {

// a job the game registers: made on a thread of its own (after the first
// game's font and title picture), once a run, when add() is given `when`
struct PrepareJob {
    std::string key;     // once a run by this
    std::string name;    // its row on the PREPARE screen
    std::string when;    // a set (its ROMs there) or a tag the window passes to add()
    std::string thread;  // the thread's name
    std::function<bool()> needed;   // not made yet (cheap: files looked at)
    // makes it: false with err (printed by the job itself) when it failed
    std::function<bool(std::string& err, const std::function<void(float)>& progress)> run;
};
// rows made elsewhere (Scud's packs on their own makers): shown and counted
struct PrepareGroup {
    std::string when;
    std::function<bool()> missing;   // something to make that has not failed (missing())
    std::function<bool()> show;      // at add(): rows shown (something is made now)
    std::function<void()> start;     // at add(): set them going
    std::function<int()> count;
    // row i: its name, state (Preparer::State) and progress 0..1
    std::function<void(int i, std::string& name, int& state, float& progress)> row;
};

class Preparer {
public:
    enum State : int { WAITING, MAKING, DONE, FAILED };
    // a row of the PREPARE screen
    struct Row { std::string name, state; bool done = false; };

    // data_root: data/ (data/<set>/ each game's ROMs)
    explicit Preparer(std::string data_root) : root_(std::move(data_root)) {}

    // the game's: its jobs and groups (before the first add), the logo run's
    // board (run_to_logo), the games' names for the rows, and the sets that are
    // only a source for other jobs (no logo of their own: Battle on the Edge)
    void register_job(PrepareJob j) { kinds_.push_back(std::move(j)); }
    void register_group(PrepareGroup g) { groups_.push_back({std::move(g), false}); }
    LogoBoard logo_board;
    std::function<std::string(const std::string& set)> title = [](const std::string& s) { return s; };
    std::vector<std::string> source_sets;

    // what is not made yet (cheap: files looked at): a game's logo; a tag's jobs and groups
    bool logo_missing(const std::string& set) const;
    bool missing(const std::string& when) const;
    // a job for each missing thing of these games (once each per run), then
    // for these tags (Cab603's "scud courses": the Courses option accepted)
    void add(const std::vector<std::string>& sets, const std::vector<std::string>& tags = {});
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
    void add_when(const std::string& when);   // with m_ held: the registered jobs and groups for it
    void wait_first();   // (on a job's thread) until the first game's pieces are out, or its run ended

    struct Group { PrepareGroup g; bool shown; };
    std::string root_;
    std::vector<PrepareJob> kinds_;
    std::vector<Group> groups_;
    std::mutex m_;
    std::vector<std::unique_ptr<Job>> jobs_;
    std::vector<std::shared_ptr<Logo>> logos_;   // run, for the main thread
    std::vector<std::string> pieces_;            // games whose font and title picture are written (take_pieces)
};

} // namespace ui
