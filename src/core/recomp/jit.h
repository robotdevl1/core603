// The recompiler (our own code): hot blocks of the game's PowerPC code are
// translated to C (ppc_emit.h) and compiled to native code by MIR (MIT,
// fetched by CMake), on the player's machine, on a thread of its own. The
// interpreter runs everything until a block is ready, and whatever a block
// does not cover. TECHNICAL.md 8.
#pragma once
#include "../cpu/ppc.h"
#include "ppc_emit.h"
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <string>
#include <unordered_map>
#include <vector>

namespace rec {

// the machine code mapped by every recompiler so far, in bytes (kept until
// the program ends: TECHNICAL 8 "The recompiler's memory")
uint64_t code_bytes();

class Jit : public ppc::NativeCode {
public:
    // ram: the work RAM at 0 (8 MB), for M3_JIT_CHECK and the code lines
    // cache: a file listing the blocks made before (read at start, written
    // at the end), so they are compiled ahead; empty: none
    Jit(ppc::Cpu& cpu, uint8_t* ram, uint32_t ram_size, const std::string& cache = {});
    ~Jit() override;

    // statistics
    uint64_t blocks_ready = 0, blocks_asked = 0, blocks_dropped = 0, invalidations = 0;
    uint64_t checked = 0, check_failures = 0, from_cache = 0;
    double compile_seconds = 0;   // on the worker thread
    // the kept code (code-<os>-<arch>.bin beside the cache): blocks loaded at
    // start, blocks whose code could not be kept, the load's time
    uint64_t code_loaded = 0, code_not_kept = 0;
    double code_load_seconds = 0;
    void wait_idle();             // tests: until every request is compiled
    // the board powers on again (before its RAM is cleared): every block
    // made goes back to waiting (parked) with its code compiled, ready again
    // the moment the same code is hot in memory; nothing compiled twice
    void power_on();
    uint64_t kept_blocks = 0;

    void note(uint32_t pc, ppc::NativeEntry& e) override;
    void poll() override;
    void code_written(uint32_t ea, uint32_t len) override;
    uint32_t run_checked(ppc::Cpu& c, ppc::NativeEntry& e, uint32_t pc) override;

private:
    struct Request { uint32_t pc, serial; std::vector<uint32_t> ops; };
    struct Result { uint32_t pc, serial; std::vector<uint32_t> ops; void* fn; };
    // blocks compiled ahead from the cache, waiting for their code to be in memory
    std::unordered_map<uint32_t, std::vector<Result>> parked;
    std::string cache_path;
    // the machine code of every block made, kept between starts (TECHNICAL 8
    // "The kept code"): the code areas (MIR's maps, or the one map loaded),
    // and per block where its code starts in them
    struct KeptBlock { uint32_t pc; std::vector<uint32_t> ops; uint32_t region, off; uint64_t hash; };
    struct Region { const uint8_t* p; size_t len; };
    std::string code_path;   // empty: none (M3_NO_CODE_CACHE)
    std::vector<Region> regions;
    std::vector<KeptBlock> kept;
    bool kept_new = false;   // code made since the file was read: written at the end
    void load_code();
    void save_code();
    std::unordered_map<uint32_t, std::vector<std::vector<uint32_t>>> known;   // every block made (pc -> its words)
    std::vector<uint32_t> order;   // the pcs of `known`, in the order first made
    bool remember(uint32_t pc, const std::vector<uint32_t>& ops);
    void install(ppc::NativeEntry& e, const Result& r);

    ppc::Cpu& cpu;
    uint8_t* ram;
    uint32_t ram_size;
    Layout layout;
    std::vector<std::vector<ppc::NativeEntry>> pages;
    std::vector<uint8_t> bits;   // RAM 64-byte lines with translated code
    uint32_t serial = 0;
    std::vector<uint8_t> check_ram;   // M3_JIT_CHECK
    std::unordered_map<uint32_t, int> check_runs;

    std::mutex mu;
    std::condition_variable cv, idle_cv;
    std::deque<Request> queue;
    std::vector<Result> done;
    size_t in_flight = 0;
    bool quit = false;
    std::vector<std::thread> workers;   // (the constructor's and destructor's only: filled while the first ones run)
    size_t worker_count = 1;            // how many there are: set before they start
    void work();
    ppc::NativeEntry* entry(uint32_t pc) {
        ppc::NativeEntry* p = cpu.ntab[pc >> 16];
        return p ? p + ((pc & 0xffff) >> 2) : nullptr;
    }
    void drop(ppc::NativeEntry& e);
};

} // namespace rec
