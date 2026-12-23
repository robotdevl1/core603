// The recompiler (our own code). See jit.h.
#include "../platform/fs.h"
#include "jit.h"
#include "../platform/threads.h"
#include <atomic>
#ifdef __linux__
#include <malloc.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#ifdef _WIN32
#include <windows.h>
#endif
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <unordered_set>

#undef MAP_FAILED   // sys/mman.h's; MIR defines its own (NULL)
extern "C" {
#include "mir.h"
#include "mir-gen.h"
#include "c2mir/c2mir.h"
}

namespace {
// fctiw with FPSCR's rounding mode, as the interpreter does it
extern "C" uint32_t m3_fctiw(double b, uint32_t rn) {
    int64_t v;
    if (std::isnan(b)) v = INT32_MIN;
    else {
        double t;
        switch (rn) {
        case 0: t = std::nearbyint(b); break;
        case 1: t = std::trunc(b); break;
        case 2: t = std::ceil(b); break;
        default: t = std::floor(b); break;
        }
        if (t > 2147483647.0) v = INT32_MAX;
        else if (t < -2147483648.0) v = INT32_MIN;
        else v = int64_t(t);
    }
    return uint32_t(int32_t(v));
}
double m3_sqrt(double d) { return std::sqrt(d); }

// Each batch is compiled in a MIR context of its own, finished (all its
// compiler data freed) once the batch's code is made: a context kept for the
// thread's life held ~340 KB a block, 20 GB after ~58,000 blocks (bug 18;
// TECHNICAL 8 "The recompiler's memory"). Two things outlive the context:
// - the machine code: MIR's finish must not unmap it (kept_code; MIR is built
//   without its 128 MB code reservation per context, CMakeLists.txt);
// - the module's data items: c2mir puts float constants compared from memory
//   (fctiwz's 2147483648.0) in data items ".lcN", and the code reads them in
//   place, inside the item's MIR_data record (mir-gen.c get_ref_value), or at
//   item->addr; the context's allocator skips freeing those (kept_data).
std::atomic<uint64_t> code_mapped{0};   // bytes asked of code_map so far (never given back; --mem-every)
// the maps MIR made for this thread's batch (its code, to be kept: Jit::work)
thread_local std::vector<std::pair<uint8_t*, size_t>> batch_maps;
#ifdef _WIN32
void* code_map(size_t len, void*) {
    code_mapped += len;
    void* p = VirtualAlloc(nullptr, len, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE);
    if (p) batch_maps.push_back({static_cast<uint8_t*>(p), len});
    return p;
}
int code_protect(void* a, size_t len, MIR_mem_protect_t p, void*) {
    DWORD old = 0;
    return VirtualProtect(a, len, p == PROT_WRITE_EXEC ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ, &old) ? 0 : -1;
}
#else
void* code_map(size_t len, void*) {
    code_mapped += len;
    void* p = mmap(nullptr, len, PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == reinterpret_cast<void*>(-1)) return nullptr;   // MIR's MAP_FAILED is NULL
    batch_maps.push_back({static_cast<uint8_t*>(p), len});
    return p;
}
int code_protect(void* a, size_t len, MIR_mem_protect_t p, void*) {
    return mprotect(a, len, p == PROT_WRITE_EXEC ? (PROT_WRITE | PROT_EXEC) : (PROT_READ | PROT_EXEC));
}
#endif
int code_keep(void*, size_t, void*) { return 0; }   // the code runs until the program ends
MIR_code_alloc kept_code{code_map, code_keep, code_protect, nullptr};

thread_local std::unordered_set<void*> kept_data;   // this thread's batch's, filled after linking
// plain malloc / free underneath: c2mir frees some of its blocks with free() itself
void* ctx_malloc(size_t n, void*) { return malloc(n); }
void* ctx_calloc(size_t k, size_t n, void*) { return calloc(k, n); }
void* ctx_realloc(void* p, size_t, size_t n, void*) { return realloc(p, n); }
void ctx_free(void* p, void*) { if (!kept_data.count(p)) free(p); }
MIR_alloc ctx_alloc{ctx_malloc, ctx_calloc, ctx_realloc, ctx_free, nullptr};
void keep_data(MIR_item_t it) {
    switch (it->item_type) {
    case MIR_data_item: kept_data.insert(it->u.data); break;
    case MIR_ref_data_item: kept_data.insert(it->u.ref_data); break;
    case MIR_lref_data_item: kept_data.insert(it->u.lref_data); break;
    case MIR_expr_data_item: kept_data.insert(it->u.expr_data); break;
    case MIR_bss_item: kept_data.insert(it->u.bss); break;
    default: return;
    }
    if (it->addr) kept_data.insert(it->addr);   // a section's start (the others lie inside it)
}
void* import_resolver(const char* name) {
    if (!strcmp(name, "sqrt")) return reinterpret_cast<void*>(m3_sqrt);
    if (!strcmp(name, "d2_fctiw")) return reinterpret_cast<void*>(m3_fctiw);   // the import's old name kept: kept code made before names it
    fprintf(stderr, "recompiler: unknown import %s\n", name);
    return nullptr;
}
// device accesses from translated code: the clock to the instruction
// (devices read the cycle count), the PC as the interpreter has it while
// running it, then the bus as the interpreter's load or store
inline void io_sync(ppc::NativeCtx* c, uint32_t idx, uint32_t pc) {
    ppc::Cpu& cpu = *c->cpu;
    cpu.tick(idx - c->synced);
    c->synced = idx;
    cpu.s.pc = pc + 4;
}
uint64_t io_read(ppc::NativeCtx* c, uint32_t ea, uint32_t size, uint32_t idx, uint32_t pc) {
    io_sync(c, idx, pc);
    ppc::Bus& b = *c->cpu->bus;
    switch (size) {
    case 1: return b.r8(ea);
    case 2: return b.r16(ea);
    case 4: return b.r32(ea);
    default: return b.r64(ea);
    }
}
void io_write(ppc::NativeCtx* c, uint32_t ea, uint64_t v, uint32_t size, uint32_t idx, uint32_t pc) {
    io_sync(c, idx, pc);
    ppc::Bus& b = *c->cpu->bus;
    switch (size) {
    case 1: b.w8(ea, uint8_t(v)); break;
    case 2: b.w16(ea, uint16_t(v)); break;
    case 4: b.w32(ea, uint32_t(v)); break;
    default: b.w64(ea, v); break;
    }
}
// why a function's machine code could not be copied to another address
// (nullptr: it can). MIR puts an item's address into code only for a
// reference operand (mir-gen.c get_ref_value: imports, data items such as
// the ".lcN" float constants, calls to functions not inlined) and for switch
// tables; anything else is relative to the code (TECHNICAL 8 "The kept code").
// The insns looked at are the function's MIR after inlining (MIR_gen puts
// them back after making the code).
const char* not_movable(MIR_item_t f) {
    for (MIR_insn_t in = DLIST_HEAD(MIR_insn_t, f->u.func->insns); in; in = DLIST_NEXT(MIR_insn_t, in)) {
        if (in->code == MIR_SWITCH || in->code == MIR_LADDR || in->code == MIR_JMPI) return "switch";
        bool call = in->code == MIR_CALL || in->code == MIR_INLINE || in->code == MIR_JCALL;
        for (size_t i = call ? 1 : 0; i < in->nops; i++) {
            if (in->ops[i].mode != MIR_OP_REF) continue;
            switch (in->ops[i].u.ref->item_type) {
            case MIR_import_item: return "import";
            case MIR_func_item: return in->ops[i].u.ref->u.func->name;
            case MIR_proto_item: continue;
            default: return "data";
            }
        }
    }
    return nullptr;
}
// MIR's own helpers (named "mir.*"), called by the code generator for some
// instructions: imports added while making the code, so not in the MIR above
bool has_builtin(MIR_module_t m) {
    for (MIR_item_t it = DLIST_HEAD(MIR_item_t, m->items); it; it = DLIST_NEXT(MIR_item_t, it))
        if (it->item_type == MIR_import_item && !strncmp(it->u.import_id, "mir.", 4)) return true;
    return false;
}
uint64_t fnv64(const std::string& s, uint64_t h = 0xcbf29ce484222325ull) {
    for (unsigned char ch : s) { h ^= ch; h *= 0x100000001b3ull; }
    return h;
}
unsigned jit_opt() { return getenv("M3_JIT_OPT") ? unsigned(atoi(getenv("M3_JIT_OPT"))) : 2u; }
#if defined(__ANDROID__)
#define M3_OS "android"
#elif defined(_WIN32)
#define M3_OS "win"
#elif defined(__linux__)
#define M3_OS "linux"
#else
#define M3_OS "other"
#endif
#if defined(__x86_64__) || defined(_M_X64)
#define M3_ARCH "x86_64"
#elif defined(__aarch64__)
#define M3_ARCH "arm64"
#else
#define M3_ARCH "other"
#endif
#ifndef M3_MIR_TAG
#define M3_MIR_TAG "?"
#endif
// the kept code's file: what all its code depends on besides each block's C
// (the prelude: the context's layout and the helpers; the system's calling
// convention; MIR's version; the optimisation level)
constexpr uint32_t KEPT_MAGIC = 0x434b334du, KEPT_VERSION = 2;   // "M3KC"
uint64_t kept_key(const rec::Layout& L) {
    return fnv64(rec::prelude(L) + "|" M3_OS "-" M3_ARCH "|" M3_MIR_TAG "|opt" + std::to_string(jit_opt()));
}
// a block's C, under a fixed name: an emitter change drops only the blocks it changes
uint64_t block_hash(uint32_t pc, const std::vector<uint32_t>& ops, const rec::Layout& L) {
    std::string c;
    rec::emit_block(c, "b", pc, ops.data(), int(ops.size()), L);
    return fnv64(c);
}
struct Src { const std::string* s; size_t pos; };
int src_getc(void* d) {
    auto* p = static_cast<Src*>(d);
    return p->pos < p->s->size() ? (unsigned char)(*p->s)[p->pos++] : EOF;
}
}

namespace rec {

uint64_t code_bytes() { return code_mapped.load(std::memory_order_relaxed); }

Jit::Jit(ppc::Cpu& c, uint8_t* r, uint32_t rs, const std::string& cache)
    : cache_path(cache), cpu(c), ram(r), ram_size(rs), layout(layout_of_cpu(c.tb_divider)) {
    // the pages code may run from: work RAM and the fixed boot ROM
    auto add = [&](uint32_t first, uint32_t last) {
        for (uint32_t p = first; p <= last; p++) {
            pages.emplace_back(1u << 14);
            cpu.ntab[p] = pages.back().data();
        }
    };
    pages.reserve(256);
    add(0x0000, (rs >> 16) - 1);
    add(0xff80, 0xffff);
    bits.assign((rs >> 9) + 16, 0);
    cpu.code_bits = bits.data();
    cpu.native = this;
    if (const char* h = getenv("M3_JIT_HOT")) cpu.native_hot = uint32_t(atoi(h));
    cpu.native_checking = getenv("M3_JIT_CHECK") != nullptr;
    cpu.nctx.cpu = &cpu;
    cpu.nctx.sqrt_fn = m3_sqrt;
    cpu.nctx.fctiw_fn = m3_fctiw;
    cpu.nctx.nan_fn = ppc::ppc_nan;
    // the check runs each block twice: devices only through the interpreter then
    if (!cpu.native_checking && !getenv("M3_JIT_NO_IO")) { cpu.nctx.rd = io_read; cpu.nctx.wr = io_write; }
    // the code of earlier runs, ready at once; then the blocks of earlier
    // runs without it: compiled ahead (serial 0: parked)
    if (!cache_path.empty() && !getenv("M3_NO_CODE_CACHE")) {
        size_t slash = cache_path.find_last_of("/\\");
        code_path = (slash == std::string::npos ? std::string() : cache_path.substr(0, slash + 1)) + "code-" M3_OS "-" M3_ARCH ".bin";
        load_code();
    }
    if (!cache_path.empty())
        if (FILE* f = fopen(cache_path.c_str(), "rb")) {
            uint32_t hdr[2] = {};
            if (fread(hdr, 4, 2, f) == 2 && hdr[0] == 0x31424432u) {   // "2DB1"
                for (uint32_t i = 0; i < hdr[1]; i++) {
                    uint32_t pn[2];
                    if (fread(pn, 4, 2, f) != 2 || pn[1] == 0 || pn[1] > uint32_t(MAX_BLOCK)) break;
                    std::vector<uint32_t> ops(pn[1]);
                    if (fread(ops.data(), 4, pn[1], f) != pn[1]) break;
                    if (remember(pn[0], ops)) { queue.push_back({pn[0], 0, std::move(ops)}); in_flight++; }
                }
            }
            fclose(f);
        }
    unsigned hw = std::thread::hardware_concurrency();
    // one on a 4-thread laptop (two would share its cores with the game: the
    // boot ran 79% -> 50%), up to 4 on 8+ threads
    unsigned n = hw >= 8 ? std::min(4u, hw / 2 - 1) : 1;
    if (const char* w = getenv("M3_JIT_THREADS")) n = std::max(1, atoi(w));
    worker_count = n;   // before any starts: a worker runs before `workers` holds it
    for (unsigned i = 0; i < n; i++) workers.emplace_back([this, i] { plat::name_thread(("jit " + std::to_string(i)).c_str()); work(); });
}

bool Jit::remember(uint32_t pc, const std::vector<uint32_t>& ops) {
    auto& v = known[pc];
    for (auto& o : v) if (o == ops) return false;
    v.push_back(ops);
    order.push_back(pc);
    return true;
}

void Jit::install(ppc::NativeEntry& e, const Result& r) {
    e.fn = reinterpret_cast<uint32_t (*)(ppc::NativeCtx*)>(r.fn);
    e.len = uint16_t(r.ops.size());
    e.last_bc = (r.ops.back() >> 26) == 16;
    e.state = ppc::NE_READY;
    blocks_ready++;
    uint32_t end = r.pc + 4 * uint32_t(r.ops.size());
    if (r.pc < ram_size)
        for (uint32_t l = r.pc >> 6; l <= (end - 1) >> 6; l++) bits[l >> 3] |= uint8_t(1u << (l & 7));
}

Jit::~Jit() {
    { std::lock_guard<std::mutex> l(mu); quit = true; }
    cv.notify_all();
    for (auto& w : workers) w.join();
    cpu.native = nullptr;
    save_code();
    if (!cache_path.empty()) {
        // a file of its own: boards of the same game (the window's and the
        // makers of logos and packs, running side by side) write it in turn
        static std::atomic<unsigned> serial{0};
        std::string tmp = cache_path + ".tmp" + std::to_string(serial++);
        if (FILE* f = fopen(tmp.c_str(), "wb")) {
            uint32_t count = 0;
            for (auto& [pc, v] : known) count += uint32_t(v.size());
            uint32_t hdr[2] = {0x31424432u, count};
            fwrite(hdr, 4, 2, f);
            std::unordered_map<uint32_t, size_t> written;   // in the order first asked for
            for (uint32_t pc : order) {
                auto& v = known[pc];
                size_t& w = written[pc];
                if (w >= v.size()) continue;
                auto& ops = v[w++];
                {
                    uint32_t pn[2] = {pc, uint32_t(ops.size())};
                    fwrite(pn, 4, 2, f);
                    fwrite(ops.data(), 4, ops.size(), f);
                }
            }
            if (fclose(f) == 0) plat::replace_file(tmp, cache_path);
        }
    }
    cpu.code_bits = nullptr;
    for (auto& p : cpu.ntab) p = nullptr;
}

// The kept code's file (TECHNICAL 8 "The kept code"): a header (magic,
// version, kept_key, regions, blocks); each region's length (u64) and bytes,
// as MIR left them; each block: pc, its word count,
// region, offset, the hash of its C, its words.
// Made from the ROMs on this machine: never shared.
void Jit::load_code() {
    auto t0 = std::chrono::steady_clock::now();
    FILE* f = fopen(code_path.c_str(), "rb");
    if (!f) return;
    uint32_t hdr[4] = {};
    uint64_t key = 0;
    bool ok = fread(hdr, 4, 2, f) == 2 && hdr[0] == KEPT_MAGIC && hdr[1] == KEPT_VERSION &&
              fread(&key, 8, 1, f) == 1 && key == kept_key(layout) && fread(hdr + 2, 4, 2, f) == 2;
    std::vector<uint64_t> lens(ok ? hdr[2] : 0);
    size_t total = 0;
    long data_at = 0;
    for (size_t i = 0; ok && i < lens.size(); i++) {
        if (i == 0) data_at = ftell(f) + 8;
        ok = fread(&lens[i], 8, 1, f) == 1 && lens[i] > 0 && lens[i] < (1u << 30) && lens[i] % 4096 == 0 &&
             fseek(f, long(lens[i]), SEEK_CUR) == 0;
        total += size_t(lens[i]);
    }
    if (!ok || lens.empty()) {
        fclose(f);
        if (!ok) fprintf(stderr, "recompiler: %s unreadable or not for this build, ignored\n", code_path.c_str());
        return;
    }
    // one map for all the code: written, then read and run only (pages stay
    // 4 KB-aligned as MIR made them: ARM's ADRP counts in pages)
    uint8_t* map = static_cast<uint8_t*>(code_map(total, nullptr));
    batch_maps.clear();
    if (!map || code_protect(map, total, PROT_WRITE_EXEC, nullptr) != 0) { fclose(f); return; }
    std::vector<size_t> at(lens.size());
    fseek(f, data_at, SEEK_SET);
    size_t pos = 0;
    for (size_t i = 0; ok && i < lens.size(); i++) {
        at[i] = pos;
        ok = fread(map + pos, 1, size_t(lens[i]), f) == lens[i] && (i + 1 == lens.size() || fseek(f, 8, SEEK_CUR) == 0);
        pos += size_t(lens[i]);
    }
    code_protect(map, total, PROT_READ_EXEC, nullptr);
    __builtin___clear_cache(reinterpret_cast<char*>(map), reinterpret_cast<char*>(map + total));
    if (!ok) { fclose(f); return; }   // the map stays (unused): rare
    uint32_t base = uint32_t(regions.size());
    for (size_t i = 0; i < lens.size(); i++) regions.push_back({map + at[i], size_t(lens[i])});
    uint64_t bad = 0;
    for (uint32_t n = 0; n < hdr[3]; n++) {
        uint32_t e[4];
        uint64_t h;
        if (fread(e, 4, 4, f) != 4 || fread(&h, 8, 1, f) != 1) break;
        if (e[1] == 0 || e[1] > uint32_t(MAX_BLOCK)) break;
        std::vector<uint32_t> ops(e[1]);
        if (fread(ops.data(), 4, e[1], f) != e[1]) break;
        if (e[2] >= lens.size() || e[3] >= lens[e[2]] || h != block_hash(e[0], ops, layout)) { bad++; continue; }
        if (!remember(e[0], ops)) continue;
        done.push_back({e[0], 0, ops, map + at[e[2]] + e[3]});   // poll() puts it in (or parks it)
        kept.push_back({e[0], std::move(ops), base + e[2], e[3], h});
        code_loaded++;
    }
    fclose(f);
    if (bad) kept_new = true;   // written again without them
    code_load_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (getenv("M3_JIT_TIMES"))
        fprintf(stderr, "kept code: %llu blocks, %.1f MB, %llu changed, %.2f s\n", (unsigned long long)code_loaded,
                total / 1048576.0, (unsigned long long)bad, code_load_seconds);
}

void Jit::save_code() {
    if (code_path.empty() || !kept_new) return;
    // only the regions some block's code is in; each block once
    std::vector<int64_t> to(regions.size(), -1);
    std::vector<uint32_t> used;
    std::unordered_set<uint64_t> seen;
    std::vector<const KeptBlock*> out;
    for (auto& k : kept) {
        if (!seen.insert(k.hash * 31 + k.pc).second) continue;
        if (to[k.region] < 0) { to[k.region] = int64_t(used.size()); used.push_back(k.region); }
        out.push_back(&k);
    }
    static std::atomic<unsigned> serial{0};
    std::string tmp = code_path + ".tmp" + std::to_string(serial++);
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    uint32_t hdr[2] = {KEPT_MAGIC, KEPT_VERSION};
    uint64_t key = kept_key(layout);
    uint32_t counts[2] = {uint32_t(used.size()), uint32_t(out.size())};
    fwrite(hdr, 4, 2, f);
    fwrite(&key, 8, 1, f);
    fwrite(counts, 4, 2, f);
    for (uint32_t r : used) {
        uint64_t len = regions[r].len;
        fwrite(&len, 8, 1, f);
        fwrite(regions[r].p, 1, regions[r].len, f);
    }
    for (const KeptBlock* k : out) {
        uint32_t e[4] = {k->pc, uint32_t(k->ops.size()), uint32_t(to[k->region]), k->off};
        fwrite(e, 4, 4, f);
        fwrite(&k->hash, 8, 1, f);
        fwrite(k->ops.data(), 4, k->ops.size(), f);
    }
    if (fclose(f) == 0) plat::replace_file(tmp, code_path);
}

void Jit::note(uint32_t pc, ppc::NativeEntry& e) {
    // the block: from pc to its first branch, or to the last instruction we
    // translate, within the 64 KB page
    const uint8_t* host = cpu.bus->rpage[pc >> 16];
    if (!host || (pc & 3)) { e.state = ppc::NE_NEVER; return; }
    auto word = [&](uint32_t a) {
        uint32_t v; memcpy(&v, host + (a & 0xffff), 4); return __builtin_bswap32(v);
    };
    Request r{pc, ++serial, {}};
    for (uint32_t a = pc; r.ops.size() < size_t(MAX_BLOCK) && (a >> 16) == (pc >> 16); a += 4) {
        uint32_t op = word(a);
        uint32_t next = ((a + 4) >> 16) == (pc >> 16) ? word(a + 4) : cpu.bus->r32(a + 4);
        if (!translatable(op, next)) break;
        r.ops.push_back(op);
        if (is_branch(op)) break;
    }
    if (!r.ops.empty()) {
        // compiled ahead from the cache (parked), or waiting in its queue
        // (then it moves to the front: no second copy)
        std::lock_guard<std::mutex> l(mu);
        auto it = parked.find(pc);
        if (it != parked.end())
            for (auto& p : it->second)
                if (p.ops == r.ops && p.fn) { install(e, p); from_cache++; return; }
        auto k = known.find(pc);
        if (k != known.end())
            for (auto& o : k->second)
                if (o == r.ops) {
                    for (auto q = queue.begin(); q != queue.end(); ++q)
                        if (q->serial == 0 && q->pc == pc && q->ops == r.ops) {
                            Request moved = std::move(*q);
                            queue.erase(q);
                            queue.push_front(std::move(moved));
                            break;
                        }
                    e.state = ppc::NE_QUEUED;   // poll() installs it when it comes
                    e.serial = 0;
                    return;
                }
    }
    if (r.ops.empty()) {
        if (getenv("M3_JIT_NEVER")) fprintf(stderr, "untranslated %08x: %08x\n", pc, word(pc));
        e.state = ppc::NE_NEVER;
        return;
    }
    e.state = ppc::NE_QUEUED;
    e.serial = r.serial;
    blocks_asked++;
    remember(pc, r.ops);
    {
        std::lock_guard<std::mutex> l(mu);
        queue.push_front(std::move(r));   // before the blocks compiled ahead
        in_flight++;
    }
    cv.notify_one();
}

void Jit::poll() {
    std::vector<Result> got;
    {
        std::lock_guard<std::mutex> l(mu);
        if (done.empty()) return;
        got.swap(done);
    }
    for (auto& r : got) {
        if (r.serial == 0) {   // compiled ahead: in at once if its code is in memory, else parked
            if (!r.fn) continue;
            ppc::NativeEntry* e = entry(r.pc);
            bool same = e && e->state != ppc::NE_READY;
            for (size_t i = 0; same && i < r.ops.size(); i++) same = cpu.bus->r32(r.pc + 4 * uint32_t(i)) == r.ops[i];
            if (same) { install(*e, r); from_cache++; continue; }
            if (e && e->state == ppc::NE_QUEUED && e->serial == 0) { e->state = ppc::NE_NONE; e->count = 0; }
            std::lock_guard<std::mutex> l(mu);
            parked[r.pc].push_back(std::move(r));
            continue;
        }
        ppc::NativeEntry* e = entry(r.pc);
        if (!e || e->state != ppc::NE_QUEUED || e->serial != r.serial) {
            if (r.fn) {   // asked before a power on: kept for when its code is hot again
                std::lock_guard<std::mutex> l(mu);
                auto& v = parked[r.pc];
                bool have = false;
                for (auto& q : v) have |= q.ops == r.ops;
                if (!have) { r.serial = 0; v.push_back(std::move(r)); }
            }
            continue;
        }
        bool same = r.fn != nullptr;
        for (size_t i = 0; same && i < r.ops.size(); i++) same = cpu.bus->r32(r.pc + 4 * uint32_t(i)) == r.ops[i];
        if (!same) { e->state = ppc::NE_NONE; e->count = 0; blocks_dropped++; continue; }
        install(*e, r);
    }
}

void Jit::power_on() {
    std::lock_guard<std::mutex> l(mu);
    uint32_t page_no[256];
    for (uint32_t p = 0, n = 0; p < 0x10000 && n < pages.size(); p++)
        if (cpu.ntab[p]) page_no[n++] = p;
    for (size_t n = 0; n < pages.size(); n++) {
        uint32_t base = page_no[n] << 16;
        for (uint32_t i = 0; i < pages[n].size(); i++) {
            ppc::NativeEntry& e = pages[n][i];
            if (e.state == ppc::NE_READY && e.fn) {
                Result r{base + 4 * i, 0, {}, reinterpret_cast<void*>(e.fn)};
                for (uint32_t k = 0; k < e.len; k++) r.ops.push_back(cpu.bus->r32(r.pc + 4 * k));
                auto& v = parked[r.pc];
                bool have = false;
                for (auto& q : v) have |= q.ops == r.ops;
                if (!have) { v.push_back(std::move(r)); kept_blocks++; }
            }
            e = ppc::NativeEntry{};   // queued ones too: their answers find no one waiting and are dropped
        }
    }
    std::fill(bits.begin(), bits.end(), 0);
    check_runs.clear();
}

void Jit::drop(ppc::NativeEntry& e) {
    e.fn = nullptr;
    e.len = 0;
    e.state = ppc::NE_NONE;
    e.count = 0;
}

void Jit::code_written(uint32_t ea, uint32_t len) {
    // every block over a written line goes; the interpreter runs it until
    // it is hot again
    for (uint32_t l = ea >> 6; l <= (ea + len - 1) >> 6; l++) {
        if (!(bits[l >> 3] >> (l & 7) & 1)) continue;
        bits[l >> 3] &= uint8_t(~(1u << (l & 7)));
        invalidations++;
        uint32_t lo = l << 6, hi = lo + 64;
        uint32_t from = lo >= 4u * (MAX_BLOCK - 1) ? lo - 4u * (MAX_BLOCK - 1) : 0;
        for (uint32_t pc = from; pc < hi; pc += 4) {
            ppc::NativeEntry* e = entry(pc);
            if (e && (e->state == ppc::NE_READY || e->state == ppc::NE_QUEUED)) {
                uint32_t end = pc + 4u * (e->state == ppc::NE_READY ? e->len : MAX_BLOCK);
                if (end > lo) drop(*e);
            }
        }
    }
}

// M3_JIT_CHECK: the block, then the interpreter from the same state over
// the same instructions; registers and RAM must agree (each block's first
// runs only)
uint32_t Jit::run_checked(ppc::Cpu& c, ppc::NativeEntry& e, uint32_t pc) {
    int& runs = check_runs[pc];
    if (runs >= 2) return e.fn(&c.nctx);
    runs++;
    checked++;
    ppc::State before = c.s;
    uint64_t cyc = c.cycles;
    uint32_t frac = c.tb_frac;
    bool dp = c.dec_pending;
    check_ram.assign(ram, ram + ram_size);
    // the other writable memories (backup RAM and its mirrors, ...), by host page
    std::vector<uint8_t*> extra;
    for (uint32_t p = 0; p < (1u << 16); p++) {
        uint8_t* h = c.bus->wpage[p];
        if (!h || (h >= ram && h < ram + ram_size)) continue;
        bool seen = false;
        for (uint8_t* x : extra) seen = seen || x == h;
        if (!seen) extra.push_back(h);
    }
    std::vector<uint8_t> extra_before(extra.size() << 16), extra_native(extra.size() << 16);
    for (size_t i = 0; i < extra.size(); i++) memcpy(&extra_before[i << 16], extra[i], 1u << 16);
    uint32_t k = e.fn(&c.nctx);
    for (size_t i = 0; i < extra.size(); i++) { memcpy(&extra_native[i << 16], extra[i], 1u << 16); memcpy(extra[i], &extra_before[i << 16], 1u << 16); }
    ppc::State native_s = c.s;
    std::vector<uint8_t> native_ram(ram, ram + ram_size);
    // again by the interpreter
    c.s = before;
    memcpy(ram, check_ram.data(), ram_size);
    const uint8_t* saved_bits = c.code_bits;
    c.code_bits = nullptr;   // the stores are repeated: no invalidation
    for (uint32_t i = 0; i < k; i++) c.step_one();
    c.code_bits = saved_bits;
    c.cycles = cyc;
    c.tb_frac = frac;
    c.dec_pending = dp;
    ppc::State interp_s = c.s;
    interp_s.tb = native_s.tb; interp_s.dec = native_s.dec;   // the caller ticks
    bool ok = memcmp(&interp_s, &native_s, sizeof interp_s) == 0;
    // doubles: NaN payloads compared as bits by memcmp; fine
    for (size_t i = 0; i < extra.size(); i++)
        if (memcmp(extra[i], &extra_native[i << 16], 1u << 16) != 0) {
            ok = false;
            if (check_failures < 20) fprintf(stderr, "M3_JIT_CHECK: other memory differs (host page %zu)\n", i);
        }
    size_t bad = ram_size;
    if (memcmp(ram, native_ram.data(), ram_size) != 0) {
        bad = 0;
        ok = false;
        while (bad < ram_size && ram[bad] == native_ram[bad]) bad++;
    }
    if (!ok) {
        if (check_failures++ < 20) {
            fprintf(stderr, "M3_JIT_CHECK: block %08x (len %u, ran %u) differs:", pc, e.len, k);
            const uint32_t* a = reinterpret_cast<const uint32_t*>(&interp_s);
            const uint32_t* b = reinterpret_cast<const uint32_t*>(&native_s);
            for (size_t i = 0; i < sizeof interp_s / 4; i++)
                if (a[i] != b[i]) fprintf(stderr, " [state+%zu interp %08x native %08x]", i * 4, a[i], b[i]);
            if (bad < ram_size) fprintf(stderr, " [ram %08zx interp %02x native %02x]", bad, ram[bad], native_ram[bad]);
            fprintf(stderr, "\n");
            for (uint32_t i = 0; i < e.len; i++) fprintf(stderr, "   %08x: %08x\n", pc + 4 * i, c.bus->r32(pc + 4 * i));
        }
    }
    // go on from the interpreter's result
    c.s.tb = before.tb; c.s.dec = before.dec;
    return k;
}

void Jit::wait_idle() {
    std::unique_lock<std::mutex> l(mu);
    idle_cv.wait(l, [&] { return in_flight == 0; });
}

void Jit::work() {
    plat::pin_thread(plat::parse_cpus(getenv("M3_JIT_CPU")));
#ifdef __linux__
    // below the game: compiling may wait, the game may not
    setpriority(PRIO_PROCESS, pid_t(syscall(SYS_gettid)), getenv("M3_JIT_NICE") ? atoi(getenv("M3_JIT_NICE")) : 10);
#elif defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
    const unsigned opt = jit_opt();
    const std::string pre = prelude(layout);
    const char* dump = getenv("M3_JIT_DUMP");   // debug: the C of each batch to this file
    static std::atomic<size_t> modules{0};
    static std::atomic<uint32_t> names{0};
    for (;;) {
        std::vector<Request> batch;
        {
            std::unique_lock<std::mutex> l(mu);
            cv.wait(l, [&] { return quit || !queue.empty(); });
            if (quit) break;
            size_t want = std::min<size_t>(400, queue.size() / worker_count + 1);
            while (!queue.empty() && batch.size() < want) { batch.push_back(std::move(queue.front())); queue.pop_front(); }
        }
        auto t0 = std::chrono::steady_clock::now();
        std::string src = pre;
        char name[48];
        std::vector<uint32_t> ids;
        for (auto& r : batch) {
            ids.push_back(names++);
            snprintf(name, sizeof name, "b%08x_%u", r.pc, ids.back());
            emit_block(src, name, r.pc, r.ops.data(), int(r.ops.size()), layout);
        }
        if (dump) if (FILE* f = fopen(dump, "a")) { fputs(src.c_str(), f); fclose(f); }
        std::vector<Result> res;
        c2mir_options opts{};
        opts.message_file = stderr;
        opts.module_num = modules++;
        Src in{&src, 0};
        batch_maps.clear();
        MIR_context_t ctx = MIR_init2(&ctx_alloc, &kept_code);   // this batch's alone (above)
        c2mir_init(ctx);
        MIR_gen_init(ctx);
        MIR_gen_set_optimize_level(ctx, opt);
        MIR_load_external(ctx, "sqrt", reinterpret_cast<void*>(m3_sqrt));
        MIR_load_external(ctx, "d2_fctiw", reinterpret_cast<void*>(m3_fctiw));
        bool ok = c2mir_compile(ctx, &opts, src_getc, &in, "blocks", nullptr) != 0;
        auto t1 = std::chrono::steady_clock::now();
        // each function: its machine code (not the thunk before it), and
        // whether that code can be kept (no address outside it baked in)
        struct Fn { void* code; bool movable; };
        std::unordered_map<std::string, Fn> fns;
        if (ok) {
            MIR_module_t m = DLIST_TAIL(MIR_module_t, *MIR_get_module_list(ctx));
            // c2mir gives memory an alias class per C type (strict aliasing):
            // a u64 store and a u32 load of the same bytes would count as
            // independent, and MIR moves or forwards one past the other. The
            // game's memory has no types: every access may alias any other
            // (TECHNICAL 8 "The helpers as macros")
            for (MIR_item_t it = DLIST_HEAD(MIR_item_t, m->items); it; it = DLIST_NEXT(MIR_item_t, it))
                if (it->item_type == MIR_func_item)
                    for (MIR_insn_t in = DLIST_HEAD(MIR_insn_t, it->u.func->insns); in; in = DLIST_NEXT(MIR_insn_t, in))
                        for (unsigned k = 0; k < in->nops; k++)
                            if (in->ops[k].mode == MIR_OP_MEM) in->ops[k].u.mem.alias = in->ops[k].u.mem.nonalias = 0;
            MIR_load_module(ctx, m);
            MIR_link(ctx, MIR_set_gen_interface, import_resolver);
            const bool builtin = has_builtin(m);
            static const bool log_movable = getenv("M3_CODE_CACHE_LOG") != nullptr;
            std::unordered_map<std::string, int> why;
            for (MIR_item_t it = DLIST_HEAD(MIR_item_t, m->items); it; it = DLIST_NEXT(MIR_item_t, it))
                if (it->item_type == MIR_func_item) {
                    const char* w = builtin ? "builtin" : not_movable(it);
                    void* code = it->u.func->call_addr ? it->u.func->call_addr : it->addr;
                    fns[it->u.func->name] = {code, w == nullptr};
                    if (log_movable) {
                        why[w ? w : "movable"]++;
                        if (w && why[w] == 1) fprintf(stderr, "code cache: %s not movable (%s)\n", it->u.func->name, w);
                    }
                } else keep_data(it);
            if (log_movable) {
                fprintf(stderr, "code cache: batch of %zu:", batch.size());
                for (auto& [k, v] : why) fprintf(stderr, " %s %d", k.c_str(), v);
                fprintf(stderr, "\n");
            }
            if (getenv("M3_JIT_TIMES"))
                fprintf(stderr, "batch %zu blocks, %zu bytes of C: c2mir %.1f ms, link+gen %.1f ms\n", batch.size(), src.size(),
                        std::chrono::duration<double>(t1 - t0).count() * 1e3,
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count() * 1e3);
        } else {
            fprintf(stderr, "recompiler: a batch of %zu blocks did not compile\n", batch.size());
        }
        std::vector<KeptBlock> keep;   // region: an index into batch_maps for now
        uint64_t not_kept = 0;
        for (size_t i = 0; i < batch.size(); i++) {
            auto& r = batch[i];
            snprintf(name, sizeof name, "b%08x_%u", r.pc, ids[i]);
            auto it = fns.find(name);
            void* fn = it == fns.end() ? nullptr : it->second.code;
            if (fn && !code_path.empty()) {
                uint32_t region = UINT32_MAX, off = 0;
                for (size_t k = 0; k < batch_maps.size(); k++) {
                    auto [p, len] = batch_maps[k];
                    if (static_cast<uint8_t*>(fn) >= p && static_cast<uint8_t*>(fn) < p + len) { region = uint32_t(k); off = uint32_t(static_cast<uint8_t*>(fn) - p); }
                }
                if (it->second.movable && region != UINT32_MAX) keep.push_back({r.pc, r.ops, region, off, block_hash(r.pc, r.ops, layout)});
                else not_kept++;
            }
            res.push_back({r.pc, r.serial, std::move(r.ops), fn});
        }
        MIR_gen_finish(ctx);
        c2mir_finish(ctx);
        MIR_finish(ctx);
        kept_data.clear();
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        bool idle;
        {
            std::lock_guard<std::mutex> l(mu);
            compile_seconds += secs;
            code_not_kept += not_kept;
            if (!keep.empty()) {
                uint32_t base = uint32_t(regions.size());
                for (auto [p, len] : batch_maps) regions.push_back({p, len});
                for (auto& k : keep) { k.region += base; kept.push_back(std::move(k)); }
                kept_new = true;
            }
            for (auto& r : res) done.push_back(std::move(r));
            in_flight -= batch.size();
            idle = queue.empty();
        }
        idle_cv.notify_all();
#ifdef __GLIBC__
        // nothing more to compile: the finished contexts' memory, kept free
        // in malloc's arenas (~230 MB after the cache's 40,000 blocks), goes
        // back to the system (TECHNICAL 8 "The leftover memory growth")
        if (idle && !getenv("M3_JIT_NO_TRIM")) malloc_trim(0);
#endif
    }
}

} // namespace rec
