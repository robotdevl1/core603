#pragma once
// The scene thread (TECHNICAL 5a "The scene thread"): at a display list's end
// the game thread fills a Scene's own fields, brings a copy of the Real3D's
// memories up to date (the pages changed since) and leaves both in a one-job
// mailbox (a newer job replaces one not yet taken); this thread builds the
// scene, the newest built is what the game thread publishes.
// M3_SCENE_INLINE=1: built on the game thread (inline(): no thread started).
// The app shell's (core); moved from main.cpp (core split step 6a). Our code (MIT).
#include "core/board/real3d.h"
#include "core/platform/threads.h"
#include "core/video/scene.h"
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace app {

class SceneWorker {
public:
    SceneWorker() : inline_(getenv("M3_SCENE_INLINE") != nullptr) {
        if (!inline_) th = std::thread([this] { run(); });
    }
    ~SceneWorker() { stop(); }
    bool is_inline() const { return inline_; }

    // the game thread: a scene to build from the board's Real3D (built here
    // at once when inline; else copied and handed over); returns the copy's bytes
    uint64_t submit(std::shared_ptr<m3::Scene> sc, m3::Real3D& r3d, std::shared_ptr<const m3::Scene>& current) {
        if (inline_) { sc->build(r3d); current = std::move(sc); return 0; }
        auto mem = free_mem();
        const uint64_t bytes = mem->refresh_from(r3d);
        std::lock_guard<std::mutex> l(mu);
        if (job.scene) dropped++;
        job = Job{std::move(sc), std::move(mem)};
        cv.notify_one();
        return bytes;
    }
    // the game thread: the newest built scene into current (none new: unchanged)
    void take(std::shared_ptr<const m3::Scene>& current) {
        if (inline_) return;
        std::lock_guard<std::mutex> l(mu);
        if (built) current = built;
    }
    // idle and its work dropped (the board powered on again, another set loaded)
    void drain() {
        std::unique_lock<std::mutex> l(mu);
        job = Job{};
        cv.wait(l, [&] { return !busy; });
        built.reset();
    }
    // seconds spent building, jobs replaced before they were taken
    std::pair<double, uint64_t> stats() {
        std::lock_guard<std::mutex> l(mu);
        return {t_build, dropped};
    }
    void stop() {
        if (!th.joinable()) return;
        { std::lock_guard<std::mutex> l(mu); stopping = true; }
        cv.notify_all();
        th.join();
    }

private:
    struct Job { std::shared_ptr<m3::Scene> scene; std::shared_ptr<m3::Real3D> mem; };
    void run() {
        plat::name_thread("scene");
        plat::pin_thread(plat::parse_cpus(getenv("M3_SCENE_CPU")));
        std::unique_lock<std::mutex> l(mu);
        for (;;) {
            cv.wait(l, [&] { return stopping || job.scene; });
            if (stopping) break;
            Job j = std::move(job);
            job = Job{};
            busy = true;
            l.unlock();
            const auto t = std::chrono::steady_clock::now();
            j.scene->build(*j.mem);
            const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
            j.mem.reset();
            l.lock();
            built = std::move(j.scene);
            t_build += dt;
            busy = false;
            cv.notify_all();
        }
    }
    // copies of the Real3D's memories (the game thread's)
    std::shared_ptr<m3::Real3D> free_mem() {
        for (auto& p : pool) if (p.use_count() == 1) return p;
        pool.push_back(std::make_shared<m3::Real3D>(m3::Real3D::scene_copy()));
        return pool.back();
    }
    const bool inline_;
    std::vector<std::shared_ptr<m3::Real3D>> pool;
    std::mutex mu;
    std::condition_variable cv;
    Job job;                                 // under mu
    bool busy = false, stopping = false;     // under mu
    std::shared_ptr<const m3::Scene> built;  // the newest built (under mu)
    double t_build = 0;                      // under mu
    uint64_t dropped = 0;                    // under mu
    std::thread th;
};

} // namespace app
