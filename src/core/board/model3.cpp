// The Model 3 board (see model3.h). Our code; the hardware as MAME 0.289's
// sega/model3.cpp describes it (BSD-3-Clause, R. Belmont, Ville Linde).
#include "model3.h"
#include "../platform/fs.h"
#include "romset_import.h"
#include "../recomp/jit.h"
#include "../platform/threads.h"
#include <condition_variable>
#include <mutex>
#include <thread>
#include <chrono>
#include <sys/stat.h>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <cstdlib>

namespace m3 {

namespace {
bool read_file(const std::string& path, std::vector<uint8_t>& out, size_t expect) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    size_t n = size_t(f.tellg());
    if (expect && n != expect) return false;
    f.seekg(0);
    out.resize(n);
    f.read(reinterpret_cast<char*>(out.data()), std::streamsize(n));
    return bool(f);
}
inline uint32_t bswap32(uint32_t v) { return __builtin_bswap32(v); }
uint32_t log_budget = 400;
}

namespace {
// one value of a flat JSON object (romset.json is ours and simple)
std::string json_value(const std::string& j, const std::string& key) {
    size_t k = j.find("\"" + key + "\"");
    if (k == std::string::npos) return {};
    size_t c = j.find(':', k);
    if (c == std::string::npos) return {};
    size_t v = j.find_first_not_of(" \t\n", c + 1);
    if (v == std::string::npos) return {};
    if (j[v] == '"') { size_t e = j.find('"', v + 1); return j.substr(v + 1, e - v - 1); }
    size_t e = j.find_first_of(",}\n", v);
    return j.substr(v, e - v);
}
}

bool Config::load(const std::string& dir, std::string& err) {
    std::vector<uint8_t> b;
    if (!read_file(dir + "/romset.json", b, 0)) { err = dir + "/romset.json missing (run tools/romtool.py)"; return false; }
    std::string j(b.begin(), b.end());
    set = json_value(j, "set");
    std::string st = json_value(j, "step");           // "2.1"
    if (st.size() == 3) step = ((st[0] - '0') << 4) | (st[2] - '0');
    cpu_hz = uint32_t(atoi(json_value(j, "cpu_mhz").c_str())) * 1000000u;
    std::string key = json_value(j, "key_5881");
    key_5881 = (key.empty() || key == "null") ? 0 : uint32_t(strtoul(key.c_str(), nullptr, 16));
    rombank2 = json_value(j, "rombank2") == "true";
    music = json_value(j, "music");
    // the bridge: MPC106 on Step 2.x, MPC105 on Step 1.x unless the set's init says MPC106
    std::string bridge = json_value(j, "bridge");
    if (bridge.empty() || bridge == "null") bridge = roms::board_value(set, "bridge");
    mpc106 = bridge == "mpc106";
    // the 53C810's place, from the set's init in MAME (romsets.json's "scsi"); a folder
    // made before the field asks the game's table; neither: MAME's usual 0xF9000000
    std::string scsi = json_value(j, "scsi");
    if (scsi.empty() || scsi == "null") scsi = roms::board_value(set, "scsi");
    scsi_base = (scsi.empty() || scsi == "null") ? 0xf9000000 : uint32_t(strtoul(scsi.c_str(), nullptr, 16));
    if (set.empty() || !cpu_hz) { err = dir + "/romset.json: not understood"; return false; }
    return true;
}

bool Model3::load(const std::string& dir, std::string& err) {
    if (!cfg.load(dir, err)) return false;
    // loaded again with another set (the menu's Game): nothing of the last one's map stays
    std::fill(std::begin(rpage), std::end(rpage), nullptr);
    std::fill(std::begin(wpage), std::end(wpage), nullptr);
    // crom.bin is read into memory (patched, and the Scud graft writes into it); the
    // banked ROM and VROM are mapped from their files (TECHNICAL 2 "The ROMs mapped from their files")
    if (!read_file(dir + "/crom.bin", crom, 0x800000)) { err = dir + "/crom.bin missing or the wrong size (run tools/romtool.py)"; return false; }
    if (!crom_bank.open(dir + "/crom_bank.bin", 0x8000000)) { err = dir + "/crom_bank.bin missing or the wrong size (run tools/romtool.py)"; return false; }
    if (!vrom.open(dir + "/vrom.bin", 0x4000000)) { err = dir + "/vrom.bin missing or the wrong size (run tools/romtool.py)"; return false; }
    if (hooks && !getenv("M3_NO_PATCH")) hooks->patch_program(cfg, crom);   // the game's patches (Daytona's: VOCAL in every country)
    if (!sound.load(dir, err)) return false;
    sound.engine_places = hooks ? hooks->engine_samples(cfg) : std::vector<std::pair<uint32_t, uint32_t>>();
    sound.voice_gain = 1.0f;
    sound.voice_places = hooks ? hooks->voice_samples(cfg, sound.voice_gain) : std::vector<std::pair<uint32_t, uint32_t>>();
    // the music board of this set only (the board can be loaded again with another set)
    if (cfg.music != "dsb2") dsb.unload();
    if (cfg.music != "dsbz80") dsbz.unload();
    if (cfg.music == "dsb2" && !dsb.load(dir)) { err = dir + "/dsb_prog.bin or dsb_mpeg.bin missing (run tools/romtool.py)"; return false; }
    if (!drive.load(dir)) drive.unload();   // no drive board program: none (a set without one)
    drive_reply = getenv("M3_DRIVE_REPLY") != nullptr;
    drive.hold_startup = !drive_reply;   // the game will not wait for the board: hold its early commands (TECHNICAL 9c6)
    if (cfg.music == "dsbz80" && !dsbz.load(dir)) { err = dir + "/dsb_prog.bin or dsb_mpeg.bin missing (run tools/romtool.py)"; return false; }
    // MAME's m_vrom: 16M words, little-endian in the file, as the hosts are
    static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "VROM is used in place as little-endian words");
    real3d.vrom = reinterpret_cast<const uint32_t*>(vrom.data());
    real3d.vrom_words = uint32_t(vrom.size() / 4);
    cpu_hz = cfg.cpu_hz;
    // instructions per line at one instruction per cycle; the time base runs at bus / 4
    cycles_per_line = uint32_t(double(cpu_hz) / (FRAME_HZ * LINES) + 0.5);
    cpu.tb_divider = (cpu_hz + BUS_HZ / 8) / (BUS_HZ / 4);
    tap.step = cfg.step;
    real3d.step = cfg.step;
    crypt.key = cfg.key_5881;
    // MAME init: Step 2.x games use the newer Real3D (315-6022) unless flagged
    real3d_pci_id = cfg.step >= 0x20 ? 0x178611db : 0x16c311db;
    return true;
}

bool Model3::load_nvram(const std::string& dir) {
    std::vector<uint8_t> b;
    bool any = false;
    // a file missing: that memory as new (blank), never the last game's. Not
    // cleared, a game switched to for the first time (Scud Race Plus after
    // Daytona 2) found the other's settings, valid by their mark and CRC, so
    // the new-EEPROM LINK ID SINGLE was skipped: Scud wrote its defaults
    // (LINK ID MASTER) over them and waited for linked cabinets ("CANCELLED")
    if (read_file(dir + "/backup.bin", b, backup.size())) { backup = b; any = true; }
    else std::fill(backup.begin(), backup.end(), uint8_t(0xff));
    if (read_file(dir + "/eeprom.bin", b, sizeof eeprom.mem)) { memcpy(eeprom.mem, b.data(), sizeof eeprom.mem); any = true; }
    else memset(eeprom.mem, 0xff, sizeof eeprom.mem);
    return any;
}

void Model3::save_nvram(const std::string& dir) {
    if (FILE* f = fopen((dir + "/backup.bin").c_str(), "wb")) { fwrite(backup.data(), 1, backup.size(), f); fclose(f); }
    if (FILE* f = fopen((dir + "/eeprom.bin").c_str(), "wb")) { fwrite(eeprom.mem, 1, sizeof eeprom.mem, f); fclose(f); }
}

void Model3::enable_recompiler() {
    jit.reset();
    // the list of blocks made, kept for the next run (made from the ROMs: never shared)
    std::string cache;
    if (!getenv("M3_NO_JIT_CACHE")) {
        plat::make_dir("cache");
        plat::make_dir("cache/" + cfg.set);
        cache = "cache/" + cfg.set + "/blocks.bin";
    }
    jit = std::make_shared<rec::Jit>(cpu, ram.data(), uint32_t(ram.size()), cache);
}

// A copy from the program ROM into the tile generator goes at ~104 words a
// line, and while a line is drawn at ~55 for the memories it fetches from
// (characters, maps; not the palette). `fetched`: one of those. The write
// waits until the chip is free, by moving the CPU's clock (exact with
// translated code: a block ends at every device access).
void Model3::tile_write_wait(bool fetched, uint64_t mask) {
    const uint32_t cost = cycles_per_line / (fetched && line < VISIBLE_LINES ? 55 : 104);
    const uint32_t words = (mask >> 32 ? 1 : 0) + (mask & 0xffffffffull ? 1 : 0);
    if (tile_free > cpu.cycles) cpu.tick(uint32_t(tile_free - cpu.cycles));
    tile_free = cpu.cycles + uint64_t(cost) * words;
}

void Model3::power_on() {
    if (jit) jit->power_on();   // the RAM is cleared: its blocks wait (compiled) for the same code again
    std::fill(ram.begin(), ram.end(), 0);
    std::fill(char_ram.begin(), char_ram.end(), 0);
    std::fill(tile_ram.begin(), tile_ram.end(), 0);
    std::fill(palette_ram.begin(), palette_ram.end(), 0);
    std::fill(crypt_ram.begin(), crypt_ram.end(), 0);
    std::fill(comm.comm_ram.begin(), comm.comm_ram.end(), 0);
    std::fill(comm.m68k_ram.begin(), comm.m68k_ram.end(), 0);
    for (auto* v : {&real3d.culling_ram, &real3d.display_list_ram, &real3d.polygon_ram, &real3d.texture_fifo})
        std::fill(v->begin(), v->end(), 0);
    for (auto& t : real3d.texture_ram) std::fill(t.begin(), t.end(), 0);
    std::fill(real3d.tex_dirty.begin(), real3d.tex_dirty.end(), 1);
    real3d.touch_all();
    real3d.texture_fifo_pos = 0;
    vid_reg0 = 0;
    tile_free = 0;
    pingpong = false;
    pingpong_line = PINGPONG_LINE;
    layer_priority = 0;
    layer_mod1 = layer_mod2 = 0;
    layer_scroll[0] = layer_scroll[1] = 0;
    real3d_status = 0;
    sound_timer_next = 0;
    vblank = false;
    frame_3d_ready = false;
    reset();
}

bool Model3::single_if_new(std::string& err) {
    if (!hooks || hooks->settings_written(eeprom)) return true;
    const bool snd = sound_enabled;
    sound_enabled = false;
    power_on();
    for (int i = 0; i < 400; i++) run_frame();
    sound_enabled = snd;
    if (!hooks->settings_written(eeprom)) { err = cfg.set + ": the game wrote no settings"; return false; }
    hooks->make_single(eeprom);
    power_on();
    frame = 0;
    return true;
}

void Model3::reset() {
    cpu.bus = this;
    cpu.reset();
    // Step 2.x carries a 603R ("Goldeneye", MAME PPC_MODEL_603R); the boot
    // ROM shows it as MPU VER.0007 REV.1202. Step 1.x: 603e (the default)
    if (cfg.step >= 0x20) cpu.s.pvr = 0x00071202;
    map(0x00000000, 0x800000, ram.data(), true);
    if (const char* w = getenv("M3_RAM_WATCH")) {   // debug: "ADDR[,LEN]": that RAM page through read64/write64, accesses in range logged
        ram_watch_len = 1;
        sscanf(w, "%x,%u", &ram_watch, &ram_watch_len);
        unmap(ram_watch & ~PAGE_MASK, PAGE_MASK + 1);
    }
    map(0xff800000, 0x800000, crom.data(), false);
    if (const char* w = getenv("M3_ROM_WATCH")) {   // debug: "ADDR,LEN[,FRAME]": reads of the fixed ROM in range logged (from FRAME)
        rom_watch_len = 1;
        sscanf(w, "%x,%x,%llu", &rom_watch, &rom_watch_len, &rom_watch_from);
        unmap(rom_watch & ~PAGE_MASK, ((rom_watch & PAGE_MASK) + rom_watch_len + PAGE_MASK) & ~PAGE_MASK);
    }
    for (uint32_t m = 0; m < 8; m++) // backup SRAM and its mirrors (0xF0.., 0xF2.., .. 0xFE..)
        map(0xf00c0000 + (m << 25), 0x20000, backup.data(), true);
    if (getenv("M3_CROM_LOG") && crom_touch.empty()) crom_touch.assign(crom_bank.size() >> 12, 0);   // debug
    set_crom_bank(0xff); // bank 0 ((~v) & 0xf = 0)
    crom_bank_reg = 0;
    if (cfg.rombank2) set_crom_bank2(0xff);
    if (cfg.key_5881) {
        // the 315-5881's RAM and its mirrors (0xF0.., 0xF2.., .. 0xFE..)
        for (uint32_t m = 0; m < 8; m++) map(0xf0180000 + (m << 25), 0x20000, crypt_ram.data(), true);
        crypt.user = this;
        crypt.read = [](void* u, uint32_t addr) -> uint16_t {
            // MAME crypt_read_callback: word n at 0xF0180000 + 4n (one 16-bit
            // word of each 32 bits is used), nothing past 0x8000
            if (addr >= 0x8000) return 0;
            auto* b = static_cast<Model3*>(u);
            b->crypt_reads++;
            const uint8_t* p = &b->crypt_ram[4 * addr];
            return uint16_t(p[0] << 8 | p[1]);
        };
        crypt.reset();
    }
    dma = Dma{};
    comm.reset();
    comm.log_frame = &frame; comm.log_pc = &cpu.s.pc;
    irq_enable = irq_state = 0;
    scsi_irq = false;
    sound_irq_enable = false;
    pci_addr = 0;
    pci_bus = pci_device = pci_function = pci_reg = 0;
    memset(mpc_regs, 0, sizeof mpc_regs);
    // reset values: MPC106 on Step 2.x and the Step 1.x sets MAME flags
    // (mpc106_init), else MPC105 on Step 1.x (mpc105_init: device ID 1, fewer
    // registers). The Step 1.5 boot ROM reads the bridge's IDs and stops if
    // they are not 1057 / 0001.
    const bool m106 = cfg.step >= 0x20 || cfg.mpc106;
    mpc_regs[0x00 / 4] = m106 ? 0x00021057 : 0x00011057;
    mpc_regs[0x04 / 4] = 0x00800006;
    mpc_regs[0x08 / 4] = 0x00060000;
    mpc_regs[0xa8 / 4] = 0x0010ff00;
    mpc_regs[0xac / 4] = 0x060c000c;
    mpc_regs[0xb8 / 4] = 0x04000000;
    if (m106) {
        mpc_regs[0x0c / 4] = 0x00000800;
        mpc_regs[0x70 / 4] = 0x00cd0000;
        mpc_regs[0xc0 / 4] = 0x00000100;
        mpc_regs[0xe0 / 4] = 0x00420fff;
        mpc_regs[0xe8 / 4] = 0x00200000;
    }
    mpc_regs[0xf0 / 4] = 0x0000ff02;
    mpc_regs[0xf4 / 4] = 0x00030000;
    mpc_regs[0xfc / 4] = 0x00000010;
    scsi = Scsi{};
    tap.reset();
    eeprom.cs = eeprom.clk = false; // its contents stay (a reboot keeps the settings)
    eeprom.write_enabled = false;
    eeprom.set_state(Eeprom93C46::IN_RESET);
    {
        uint64_t f0 = io.log_from, f1 = io.log_until, *lf = io.log_frame;   // a debug log asked for before power on
        io = Io5649{};
        io.log_from = f0; io.log_until = f1; io.log_frame = lf;
    }
    io.user = this;
    io.port_out_cb = [](void* u, int port, uint8_t v) {
        auto* b = static_cast<Model3*>(u);
        if (port == 4) b->drive.command(v);   // port E: the drive board's command latch
        if (port == 0) { // port A: EEPROM lines and the controls bank
            // in MAME's order (model3.cpp eeprom_w): data, clock, then chip
            // select; a write raising CS and CLK together is no clock edge
            b->eeprom.now = b->cpu.cycles;
            b->eeprom.set_di((v >> 5) & 1);
            b->eeprom.set_clk((v >> 7) & 1);
            b->eeprom.set_cs((v >> 6) & 1);
            b->io.in_port[1] = (v & 1) ? 1 : 0; // remember the bank (bit 0)
        }
    };
    io.analog_src = inputs.analog;
    io.port_in_cb = [](void* u, int port) -> uint8_t {
        auto* b = static_cast<Model3*>(u);
        switch (port) {
        case 1: { // port B: IN0 or IN1 by port A bit 0
            if (b->io.port_value[0] & 1)
                return uint8_t((b->inputs.in1 & ~0x20) | (b->eeprom.dout ? 0x20 : 0));
            return b->inputs.in0;
        }
        case 2: return b->inputs.in2;
        case 3: return b->drive_reply && b->drive.present() ? b->drive.reply() : b->inputs.in3;   // port D: the drive board's answer
        case 6: return b->inputs.dsw;
        default: return 0xff;
        }
    };
    frame = 0;
    line = 0;
    sound.reset();
    dsb.reset();
    dsbz.reset();
    drive.reset();
    audio.clear();
    sample_acc = 0;
    snd_writes.clear();
    snd_replies_due.clear();
    snd_replies.clear();
}

void Model3::set_crom_bank(uint8_t v) {
    crom_bank_reg = v;
    uint32_t bank = (~v) & 0xf;
    size_t off = size_t(bank) * 0x800000;
    crom_off_ff = off;
    if (off + 0x800000 <= crom_bank.size() && crom_touch.empty()) map(0xff000000, 0x800000, crom_bank.data() + off, false);
    else unmap(0xff000000, 0x800000); // past the fitted ROMs: reads go to io (0xff); M3_CROM_LOG: read through it
}

// Daytona 2: a second window on the banked ROM at 0xC3000000, its bank
// written at 0xC3800000; the same write moves the 0xFF000000 window too
// (MAME daytona2_rombank_w)
void Model3::set_crom_bank2(uint8_t v) {
    crom_bank2_reg = v;
    uint32_t bank = (~v) & 0xf;
    size_t off = size_t(bank) * 0x800000;
    crom_off_ff = crom_off_c3 = off;
    if (!crom_touch.empty()) { unmap(0xc3000000, 0x800000); unmap(0xff000000, 0x800000); return; }
    map(0xc3000000, 0x800000, crom_bank.data() + off, false);
    map(0xff000000, 0x800000, crom_bank.data() + off, false);
}

void Model3::note_unknown(uint32_t a) {
    uint32_t page = a & 0xffff0000u;
    for (auto& u : unknown_pages) if (u.page == page) { u.count++; return; }
    unknown_pages.push_back({page, 1, cpu.s.pc, a});
}

void Model3::update_irq() {
    // MAME: the 53C810's interrupt is a pulse; the line stays asserted until
    // the next update (the next scanline at the latest)
    cpu.irq_line = (irq_enable & irq_state) || scsi_irq;
    if (cpu.irq_line) scsi_irq = false;
}

namespace {
double prof_now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}

// ---- the sound boards on a thread of their own: started at a frame's beginning
// with the last frame's bytes, waited for at its end (so idle between frames)
struct Model3::SoundWorker {
    std::thread th;
    std::mutex mu;
    std::condition_variable cv;
    bool go = false, busy = false, quit = false;
    double work_s = 0;   // this frame's work (under mu)
    std::vector<std::pair<int, uint8_t>> writes;    // the frame to run: the main CPU's bytes (line, byte)
    std::vector<std::pair<int, uint8_t>> replies;   // its replies (line, byte)
    std::vector<int16_t> out;                       // its samples
};

Model3::Model3() = default;

Model3::~Model3() {
    if (snd_worker) {
        { std::lock_guard<std::mutex> l(snd_worker->mu); snd_worker->quit = true; }
        snd_worker->cv.notify_all();
        snd_worker->th.join();
    }
}

void Model3::sound_line(int l, std::vector<int16_t>& out) {
    // the sound board keeps pace, a line at a time (44100 / (57.52 * 424) samples)
    const bool pr = profile;
    double pt = pr ? prof_now() : 0;
    auto lap = [&](double& part) { if (pr) { const double t = prof_now(); part += t - pt; pt = t; } };
    sample_acc += double(SoundBoard::SAMPLE_RATE) / (FRAME_HZ * LINES);
    int n = int(sample_acc);
    sample_acc -= n;
    size_t first = out.size() / 2;
    // the loudest of the shares on the whole, the others' difference slot by slot
    const float engine = engine_volume < 0 || sound.engine_places.empty() ? sfx_volume : engine_volume;
    const float voice = voice_volume < 0 || sound.voice_places.empty() ? sfx_volume : voice_volume;
    const float whole = std::max({sfx_volume, engine, std::min(voice, 1.0f)});   // (voices over 1: louder in their slots only)
    sound.set_mix(whole > 0 ? engine / whole : 1.0f, whole > 0 ? sfx_volume / whole : 1.0f, whole > 0 ? voice / whole : 1.0f);
    sound.run(n, out);
    if (whole < 0.999f)
        for (size_t i = first * 2; i < out.size(); i++) out[i] = int16_t(float(out[i]) * whole);
    lap(prof.sound);
    dsb.run(n, out, first);   // the music board adds its stream on top
    dsbz.run(n, out, first);
    if (hooks) hooks->add_music(*this, l, n, out, first);   // the game's own music (Daytona's: Scud's race tunes)
    lap(prof.music);
    if (hooks) hooks->add_effects(*this, n, out, first);    // and effects (Daytona's: SB's special cars)
    lap(prof.extra);
}

uint8_t Model3::uart_reply() {
    if (!snd_async) return sound.reply();
    if (snd_replies.empty()) return 0;
    const uint8_t b = snd_replies.front();
    snd_replies.pop_front();
    return b;
}

void Model3::sound_wait() {
    if (!snd_async || !snd_worker) return;
    SoundWorker& w = *snd_worker;
    std::unique_lock<std::mutex> l(w.mu);
    if (w.busy) {
        const double t = prof_now();
        w.cv.wait(l, [&] { return !w.busy; });
        snd_wait_s += prof_now() - t;
    }
    snd_work_s += w.work_s;
    w.work_s = 0;
    audio.insert(audio.end(), w.out.begin(), w.out.end());
    w.out.clear();
    snd_replies_due.insert(snd_replies_due.end(), w.replies.begin(), w.replies.end());   // seen from the same lines next frame
    w.replies.clear();
}

void Model3::run_frame() {
    const bool pr = profile;
    double pt = pr ? prof_now() : 0;
    auto lap = [&](double& part) { if (pr) { const double t = prof_now(); part += t - pt; pt = t; } };
    if (pr) prof.frames++;
    const bool async = sound_thread && sound_enabled;
    if (async != snd_async) {   // switched (the sound turned off for an unseen run): nothing carried over
        snd_writes.clear();
        snd_replies_due.clear();
        snd_replies.clear();
        snd_async = async;
    }
    if (snd_async) {
        if (!snd_worker) {
            snd_worker = std::make_unique<SoundWorker>();
            snd_worker->th = std::thread([this] {
                plat::name_thread("sound");
                plat::pin_thread(plat::parse_cpus(getenv("M3_SOUND_CPU")));
                SoundWorker& w = *snd_worker;
                std::unique_lock<std::mutex> l(w.mu);
                for (;;) {
                    w.cv.wait(l, [&] { return w.go || w.quit; });
                    if (w.quit) return;
                    w.go = false;
                    l.unlock();
                    const double t0 = prof_now();
                    size_t k = 0;
                    for (int sl = 0; sl < LINES; sl++) {
                        for (; k < w.writes.size() && w.writes[k].first <= sl; k++) {
                            const uint8_t v = w.writes[k].second;
                            sound.from_main(v); dsb.from_main(v); dsbz.from_main(v);
                        }
                        sound_line(sl, w.out);
                        while (sound.reply_ready()) w.replies.push_back({sl, sound.reply()});
                    }
                    const double t1 = prof_now();
                    l.lock();
                    w.work_s += t1 - t0;
                    w.busy = false;
                    w.cv.notify_all();
                }
            });
        }
        // the last frame's bytes to the sound thread, which runs that frame while this one runs
        SoundWorker& w = *snd_worker;
        {
            std::lock_guard<std::mutex> l(w.mu);
            w.writes.swap(snd_writes);
            w.go = w.busy = true;
        }
        w.cv.notify_all();
        snd_writes.clear();
    }
    for (line = 0; line < LINES; line++) {
        // the sound board's replies from two frames back, at the line after the one that made them (as inline)
        while (!snd_replies_due.empty() && snd_replies_due.front().first < line) {
            snd_replies.push_back(snd_replies_due.front().second);
            snd_replies_due.pop_front();
        }
        // MAME: line 384 raises 0x02 (vblank), every other line raises 0x0C
        if (line == VISIBLE_LINES) { set_irq(0x02, true); vblank = true; }
        else set_irq(0x0c, true);
        if (line == 0) vblank = false;
        if (line == pingpong_line) pingpong = !pingpong;
        uint64_t target = cpu.cycles + cycles_per_line;
        // the sound board's 1 ms tick (stand-in until the sound board exists)
        while (cpu.cycles < target) {
            uint64_t stop = target;
            if (sound_irq_enable && sound_timer_next < stop) stop = sound_timer_next;
            cpu.run(stop);
            if (pc_samples) { pc_samples->push_back(cpu.s.pc); if (pc_samples_cycles) pc_samples->push_back(uint32_t(cpu.cycles)); }
            if (halted) { sound_wait(); return; }
            if (sound_irq_enable && cpu.cycles >= sound_timer_next) {
                set_irq(0x40, true);
                sound_timer_next += cpu_hz / 1000;
            }
        }
        lap(prof.cpu);
        if (sound_enabled && !snd_async) {
            sound_line(line, audio);
            if (pr) pt = prof_now();
        }
    }
    for (auto& r : snd_replies_due) snd_replies.push_back(r.second);   // made on the last line
    snd_replies_due.clear();
    sound_wait();
    comm.end_frame();
    comm.log_end_frame();
    drive.run_frame(FRAME_HZ, inputs.analog[0]);   // the wheel's place: our steering (no motor turns it here)
    frame++;
}

// ---- the 64-bit bus: narrow accesses become masked 64-bit ones, as MAME does

uint8_t Model3::io_r8(uint32_t a) { int sh = (7 - (a & 7)) * 8; return uint8_t(read64(a & ~7u, 0xffull << sh) >> sh); }
uint16_t Model3::io_r16(uint32_t a) { int sh = (6 - (a & 6)) * 8; return uint16_t(read64(a & ~7u, 0xffffull << sh) >> sh); }
uint32_t Model3::io_r32(uint32_t a) { int sh = (a & 4) ? 0 : 32; return uint32_t(read64(a & ~7u, 0xffffffffull << sh) >> sh); }
uint64_t Model3::io_r64(uint32_t a) { return read64(a & ~7u, ~0ull); }
void Model3::io_w8(uint32_t a, uint8_t v) { int sh = (7 - (a & 7)) * 8; write64(a & ~7u, uint64_t(v) << sh, 0xffull << sh); }
void Model3::io_w16(uint32_t a, uint16_t v) { int sh = (6 - (a & 6)) * 8; write64(a & ~7u, uint64_t(v) << sh, 0xffffull << sh); }
void Model3::io_w32(uint32_t a, uint32_t v) { int sh = (a & 4) ? 0 : 32; write64(a & ~7u, uint64_t(v) << sh, 0xffffffffull << sh); }
void Model3::io_w64(uint32_t a, uint64_t v) { write64(a & ~7u, v, ~0ull); }

namespace {
inline uint64_t ld64(const uint8_t* p) { uint64_t v; memcpy(&v, p, 8); return __builtin_bswap64(v); }
inline void st64(uint8_t* p, uint64_t v, uint64_t m) {
    uint64_t o = ld64(p);
    v = __builtin_bswap64((o & ~m) | (v & m));
    memcpy(p, &v, 8);
}
}

uint64_t Model3::read64(uint32_t a, uint64_t mask) {
    if (rom_watch_len && a >= 0xff800000) {   // debug: the watched fixed ROM pages
        if (frame >= rom_watch_from && a + 8 > rom_watch && a < rom_watch + rom_watch_len)
            fprintf(stderr, "rom r %08x pc %08x lr %08x frame %llu\n", a, cpu.s.pc, cpu.s.lr, (unsigned long long)frame);
        return ld64(crom.data() + (a - 0xff800000)) & mask;
    }
    if (ram_watch_len && a < 0x800000) {   // debug: the watched RAM page
        uint64_t v = 0;
        for (int i = 0; i < 8; i++) v = v << 8 | ram[a + i];
        for (int i = 0; i < 8; i++)
            if ((mask >> (56 - 8 * i)) & 0xff && a + i >= ram_watch && a + i < ram_watch + ram_watch_len)
                fprintf(stderr, "ram r %06x = %02x pc %08x lr %08x frame %llu\n", a + i, ram[a + i], cpu.s.pc, cpu.s.lr, (unsigned long long)frame);
        return v & mask;
    }
    if (io_hist) (*io_hist)[(a & ~0xfffu) | 1]++;
    if (!crom_touch.empty() && ((a >= 0xff000000 && a < 0xff800000) || (a >= 0xc3000000 && a < 0xc3800000))) {
        size_t off = (a >= 0xff000000 ? crom_off_ff + (a - 0xff000000) : crom_off_c3 + (a - 0xc3000000));
        if (off + 8 > crom_bank.size()) return ~0ull;
        uint32_t& t = crom_touch[off >> 12];
        static const long long who_from = getenv("M3_CROM_WHO") ? atoll(getenv("M3_CROM_WHO")) : -1;   // debug: who first reads each 64 KB from frame N
        static std::vector<bool> said;
        if (who_from >= 0 && (long long)frame >= who_from) {
            {
                if (said.empty()) said.assign(crom_bank.size() >> 16, false);
                if (!said[off >> 16]) { said[off >> 16] = true; fprintf(stderr, "crom %07zx f%llu pc %08x lr %08x\n", off, (unsigned long long)frame, cpu.s.pc, cpu.s.lr); }
            }
        }
        if (!t) t = uint32_t(frame + 1);
        return ld64(crom_bank.data() + off) & mask;
    }
    // the RTC first: the boot times the CPU against its seconds, ~500k reads
    // a frame (0xF0140000 and its mirrors every 0x02000000 up to 0xFE)
    if ((a & 0xf0ffffc0u) == 0xf0140000u && (a >> 24) <= 0xfe && !((a >> 24) & 1)) {
        int off = int((a & 0x38) >> 3) * 2;
        uint64_t r = 0;
        rtc.emulated = double(cpu.cycles) / cpu_hz;   // to the instruction (the boot times the CPU against it)
        if (mask >> 56) r |= uint64_t((uint32_t(rtc.read(off)) << 24) | 0x30000) << 32;
        if (mask & 0xff000000ull) r |= (uint32_t(rtc.read(off + 1)) << 24) | 0x30000;
        return r;
    }
    // MPC106 (init_bass installs these over the mirrors)
    if ((a & ~7u) == 0xf0800cf8 || (a >= 0xfec00000 && a <= 0xfedfffff)) {
        if (mask >> 32) return uint64_t(pci_addr) << 32;
        return 0;
    }
    if ((a & ~7u) == 0xf0c00cf8 || (a >= 0xfee00000 && a <= 0xfeffffff)) {
        if (pci_device == 0) {
            return (uint64_t(bswap32(mpc_regs[(pci_reg / 2 + 1) & 0x3f])) << 32) | bswap32(mpc_regs[(pci_reg / 2) & 0x3f]);
        }
        uint32_t v = bswap32(pci_get());
        return (mask >> 32) ? uint64_t(v) << 32 : v;
    }
    if (a >= 0xf8fff000 && a <= 0xf8fff0ff) {
        int o = (a - 0xf8fff000) >> 3;
        return (uint64_t(mpc_regs[(o * 2) & 0x3f]) << 32) | mpc_regs[(o * 2 + 1) & 0x3f];
    }
    if (cfg.step >= 0x20 && a >= 0xc2000000 && a <= 0xc20000ff) return dma_r(int((a - 0xc2000000) >> 3), mask);
    if (cfg.step >= 0x15 && a >= 0xc0000000 && a <= 0xc003ffff) return comm.read64(a - 0xc0000000, mask);
    if (cfg.step < 0x20 && a >= cfg.scsi_base && a <= cfg.scsi_base + 0xff) {
        int reg = int(a - cfg.scsi_base);
        uint64_t r = 0;
        for (int i = 0; i < 8; i++)
            if ((mask >> (56 - i * 8)) & 0xff) r |= uint64_t(scsi_r(reg + i)) << (56 - i * 8);
        return r;
    }
    if (a >= 0x84000000 && a <= 0x8400003f) {
        real3d_status ^= ~0ull;
        if (a == 0x84000000) {
            real3d_status &= ~0x0000000200000000ull;
            if (vblank) real3d_status |= 0x0000000200000000ull;
        }
        return real3d_status;
    }
    if (a >= 0xf1000000 && a <= 0xf10f7fff) return ld64(&char_ram[a - 0xf1000000]);
    if (a >= 0xf10f8000 && a <= 0xf10fffff) return ld64(&tile_ram[a - 0xf10f8000]);
    if (a >= 0xf1100000 && a <= 0xf111ffff) return ld64(&palette_ram[a - 0xf1100000]);
    if (a >= 0xf1180000 && a <= 0xf11800ff) {
        switch (a & 0xff) {
        case 0x00: return vid_reg0;
        case 0x08: return ~0ull;
        case 0x20: return uint64_t(layer_priority) << 48;
        case 0x40: return (uint64_t(layer_mod1) << 32) | layer_mod2;
        }
        return 0;
    }
    // the 0xF0 I/O block and its mirrors every 0x02000000 up to 0xFE
    if ((a >> 24) >= 0xf0 && (a >> 24) <= 0xfe && !((a >> 24) & 1)) {
        uint32_t b = a & 0xf0ffffff;
        if (b >= 0xf0040000 && b <= 0xf004003f) {
            int off = int((b - 0xf0040000) >> 3) * 2;
            uint64_t r = 0;
            if (mask & 0xff00000000000000ull) r |= uint64_t(io.read(off)) << 56;
            if (mask & 0x00000000ff000000ull) r |= uint64_t(io.read(off + 1)) << 24;
            if (io.log_frame && frame >= io.log_from && frame <= io.log_until)
                fprintf(stderr, "  io read at %08x mask %016llx pc %08x lr %08x\n", a, (unsigned long long)mask, cpu.s.pc, cpu.s.lr);
            return r;
        }
        if (b >= 0xf0080000 && b <= 0xf008ffff) { // i8251: even = data, odd = status
            uint64_t r = 0;
            for (int i = 0; i < 8; i++)
                if ((mask >> (56 - i * 8)) & 0xff) {
                    uint8_t v;
                    if (i & 1) v = uint8_t(0x85 | (uart_ready() ? 0x02 : 0)); // TxRDY TxEMPTY DSR (+RxRDY)
                    else v = uart_reply();
                    static const bool log_uart = getenv("M3_LOG_UART") != nullptr;   // debug: every UART read
                    if (log_uart) fprintf(stderr, "uart r +%u = %02x frame %llu pc %08x\n", unsigned(b - 0xf0080000) + i, v, (unsigned long long)frame, cpu.s.pc);
                    r |= uint64_t(v) << (56 - i * 8);
                }
            return r;
        }
        if (b >= 0xf0100000 && b <= 0xf010003f) {
            switch (b & 0x38) {
            case 0x08: if (mask >> 56) return uint64_t(crom_bank_reg) << 56; break;
            case 0x10:
                if (mask >> 56) return uint64_t(tap.tdo) << 61;
                if (mask & 0xff000000ull) return uint64_t(irq_enable) << 24;
                break;
            case 0x18: return (uint64_t(irq_state) << 56) | 0xff000000ull;
            }
            return 0;
        }
        if (cfg.key_5881 && b >= 0xf01a0000 && b <= 0xf01a003f) return crypt_r(b & 0x3f, mask);
    }
    if (a >= 0xff000000) return ~0ull; // banked CROM past the fitted chips
    unknown_reads++;
    note_unknown(a);
    if (log_io || log_budget) {
        if (log_budget) log_budget--;
        fprintf(stderr, "read  %08x mask %016llx (pc %08x) frame %llu\n", a, (unsigned long long)mask, cpu.s.pc, (unsigned long long)frame);
    }
    return 0;
}

void Model3::write64(uint32_t a, uint64_t data, uint64_t mask) {
    if (ram_watch_len && a < 0x800000) {   // debug: the watched RAM page
        for (int i = 0; i < 8; i++)
            if ((mask >> (56 - 8 * i)) & 0xff) {
                uint8_t b = uint8_t(data >> (56 - 8 * i));
                if (a + i >= ram_watch && a + i < ram_watch + ram_watch_len)
                    fprintf(stderr, "ram w %06x = %02x pc %08x lr %08x frame %llu\n", a + i, b, cpu.s.pc, cpu.s.lr, (unsigned long long)frame);
                ram[a + i] = b;
            }
        return;
    }
    if (io_hist) (*io_hist)[a & ~0xfffu]++;
    if ((a & ~7u) == 0xf0800cf8 || (a >= 0xfec00000 && a <= 0xfedfffff)) {
        if (mask >> 32) {
            uint32_t d = bswap32(uint32_t(data >> 32));
            if (((d >> 8) & 0xffffff) == 0x800000) pci_addr = d & 0xff;
            else {
                pci_addr = uint32_t(data >> 32);
                pci_bus = (d >> 16) & 0xff;
                pci_device = (d >> 11) & 0x1f;
                pci_function = (d >> 8) & 7;
                pci_reg = (d >> 2) & 0x3f;
            }
        }
        return;
    }
    if ((a & ~7u) == 0xf0c00cf8 || (a >= 0xfee00000 && a <= 0xfeffffff)) {
        if (pci_device == 0) {
            mpc_regs[(pci_reg / 2 + 1) & 0x3f] = bswap32(uint32_t(data >> 32));
            mpc_regs[(pci_reg / 2) & 0x3f] = bswap32(uint32_t(data));
            return;
        }
        if (mask & 0xffffffffull) pci_set(bswap32(uint32_t(data)));
        return;
    }
    if (a >= 0xf8fff000 && a <= 0xf8fff0ff) {
        int o = (a - 0xf8fff000) >> 3;
        mpc_regs[(o * 2) & 0x3f] = uint32_t(data >> 32);
        mpc_regs[(o * 2 + 1) & 0x3f] = uint32_t(data);
        return;
    }
    if (cfg.step >= 0x20 && a >= 0xc2000000 && a <= 0xc20000ff) { dma_w(int((a - 0xc2000000) >> 3), data, mask); return; }
    if (cfg.step >= 0x15 && a >= 0xc0000000 && a <= 0xc003ffff) { comm.write64(a - 0xc0000000, data, mask); return; }
    if (cfg.rombank2 && a >= 0xc3800000 && a <= 0xc3800007) { if (mask >> 56) set_crom_bank2(uint8_t(data >> 56)); return; }
    if (cfg.step < 0x20 && a >= cfg.scsi_base && a <= cfg.scsi_base + 0xff) {
        int reg = int(a - cfg.scsi_base);
        for (int i = 0; i < 8; i++)
            if ((mask >> (56 - i * 8)) & 0xff) scsi_w(reg + i, uint8_t(data >> (56 - i * 8)));
        return;
    }
    if (a >= 0x88000000 && a <= 0x88000007) { display_list_end(); return; }
    if (a >= 0x8e000000 && a <= 0x8e0fffff) {
        uint32_t o = (a - 0x8e000000) / 4;
        static const int64_t dl_watch = getenv("M3_DL_WATCH") ? strtoll(getenv("M3_DL_WATCH"), nullptr, 16) : -1;   // debug: CPU writes to a display-list word (hex), with pc / lr
        if (dl_watch >= 0 && (o == uint32_t(dl_watch) || o + 1 == uint32_t(dl_watch)))
            fprintf(stderr, "dl w %05x = %016llx pc %08x lr %08x frame %llu\n", o, (unsigned long long)data, cpu.s.pc, cpu.s.lr, (unsigned long long)frame);
        real3d.touch(Real3D::DISPLAY_LIST, o);
        if (mask >> 32) real3d.display_list_ram[o] = bswap32(uint32_t(data >> 32));
        if (mask & 0xffffffffull) real3d.display_list_ram[o + 1] = bswap32(uint32_t(data));
        return;
    }
    if (a >= 0x98000000 && a <= 0x980fffff) {
        uint32_t o = (a - 0x98000000) / 4;
        real3d.touch(Real3D::POLYGON, o);
        if (mask >> 32) real3d.polygon_ram[o] = bswap32(uint32_t(data >> 32));
        if (mask & 0xffffffffull) real3d.polygon_ram[o + 1] = bswap32(uint32_t(data));
        return;
    }
    if (a >= 0xf1000000 && a <= 0xf10f7fff) { if (tile_wait) tile_write_wait(true, mask); st64(&char_ram[a - 0xf1000000], data, mask); return; }
    if (a >= 0xf10f8000 && a <= 0xf10fffff) { if (tile_wait) tile_write_wait(true, mask); st64(&tile_ram[a - 0xf10f8000], data, mask); return; }
    if (a >= 0xf1100000 && a <= 0xf111ffff) { if (tile_wait) tile_write_wait(false, mask); st64(&palette_ram[a - 0xf1100000], data, mask); return; }
    if (a >= 0xf1180000 && a <= 0xf11800ff) {
        switch (a & 0xff) {
        case 0x00: vid_reg0 = (vid_reg0 & ~mask) | (data & mask); break;
        case 0x08: // high word: the line the Real3D changes buffers at
            if (mask >> 32) { const int l = int(bswap32(uint32_t(data >> 32)) & 0x1ff); pingpong_line = l < VISIBLE_LINES ? l : PINGPONG_LINE; }
            break;
        case 0x10: set_irq(uint8_t(data >> 56), false); break; // VBL IRQ acknowledge
        case 0x20: layer_priority = uint16_t(data >> 48); break;
        case 0x40: {   // the layers' colour offsets (docs/TECHNICAL 5 "The tile layers' colour offsets"); a 32-bit write sets one
            const uint64_t v = (((uint64_t(layer_mod1) << 32) | layer_mod2) & ~mask) | (data & mask);
            layer_mod1 = uint32_t(v >> 32); layer_mod2 = uint32_t(v);
            break;
        }
        case 0x60: layer_scroll[0] = (layer_scroll[0] & ~mask) | (data & mask); break;
        case 0x68: layer_scroll[1] = (layer_scroll[1] & ~mask) | (data & mask); break;
        }
        return;
    }
    if ((a >> 24) >= 0xf0 && (a >> 24) <= 0xfe && !((a >> 24) & 1)) {
        uint32_t b = a & 0xf0ffffff;
        if (b >= 0xf0040000 && b <= 0xf004003f) {
            int off = int((b - 0xf0040000) >> 3) * 2;
            if (mask & 0xff00000000000000ull) io.write(off, uint8_t(data >> 56));
            if (mask & 0x00000000ff000000ull) io.write(off + 1, uint8_t(data >> 24));
            return;
        }
        if (b >= 0xf0080000 && b <= 0xf008ffff) {
            for (int i = 0; i < 8; i++) {
                if (!((mask >> (56 - i * 8)) & 0xff)) continue;
                uint8_t v = uint8_t(data >> (56 - i * 8));
                uint32_t off = (b - 0xf0080000) + uint32_t(i);
                static const bool log_uart = getenv("M3_LOG_UART") != nullptr;   // debug: every UART write
                if (log_uart) fprintf(stderr, "uart w +%u = %02x frame %llu pc %08x\n", off, v, (unsigned long long)frame, cpu.s.pc);
                if (off == 0) {
                    set_irq(0x40, false);
                    if (hooks) {
                        const uint8_t was = v;
                        v = hooks->sound_byte(*this, v, uart_last);   // the game's (Daytona's: the announcer calls the grafted Scud course)
                        if (log_uart && v != was) fprintf(stderr, "uart: %02x sent as %02x (frame %llu)\n", was, v, (unsigned long long)frame);
                    }
                    uart_last[0] = uart_last[1]; uart_last[1] = v;
                    if (snd_async) snd_writes.push_back({line, v});   // to the sound thread with the next frame
                    else { sound.from_main(v); dsb.from_main(v); dsbz.from_main(v); }
                }
                else if (off == 4) {
                    if (v & 0x20) {
                        if (!sound_irq_enable) sound_timer_next = cpu.cycles + cpu_hz / 1000;
                        sound_irq_enable = true;
                    } else { sound_irq_enable = false; set_irq(0x40, false); }
                }
            }
            return;
        }
        if (b >= 0xf0100000 && b <= 0xf010003f) {
            switch (b & 0x38) {
            case 0x08:
                if (mask >> 56) set_crom_bank(uint8_t(data >> 56));
                if (mask & 0xff000000ull) {
                    uint32_t d = uint32_t(data >> 24) & 0xff;
                    tap.write((d >> 6) & 1, (d >> 2) & 1, (d >> 5) & 1, (d >> 7) & 1);
                }
                break;
            case 0x10: if (mask & 0xff000000ull) { irq_enable = uint8_t(data >> 24); update_irq(); } break;
            case 0x18: if ((mask & 0xff000000ull) == 0xff000000ull) update_irq(); break;
            }
            return;
        }
        if (cfg.key_5881 && b >= 0xf01a0000 && b <= 0xf01a003f) { crypt_w(b & 0x3f, data, mask); return; }
        if (b >= 0xf0140000 && b <= 0xf014003f) {
            int off = int((b - 0xf0140000) >> 3) * 2;
            if (mask >> 56) rtc.write(off, uint8_t(data >> 56));
            if (mask & 0xff000000ull) rtc.write(off + 1, uint8_t(data >> 24));
            return;
        }
    }
    unknown_writes++;
    note_unknown(a);
    if (log_io || log_budget) {
        if (log_budget) log_budget--;
        fprintf(stderr, "write %08x = %016llx mask %016llx (pc %08x)\n", a, (unsigned long long)data,
                (unsigned long long)mask, cpu.s.pc);
    }
}

// ---- PCI configuration (devices behind the MPC106)

uint32_t Model3::pci_get() {
    switch (pci_device) {
    case 11: if (pci_reg == 0x14) return 0; [[fallthrough]];
    case 13: if (pci_reg == 0) return real3d_pci_id; break; // Real3D: 315-5827 (Step 1.x), 315-6022 (2.x)
    case 14: if (pci_reg == 0) return 0x00011000; break; // NCR/LSI 53C810
    case 16: if (pci_reg == 0) return 0x182711db; break; // 315-6183? (MAME: used by Daytona 2)
    }
    return 0;
}

void Model3::pci_set(uint32_t) {}

// ---- 53C810: the SCRIPTS processor as the Real3D's DMA engine

uint8_t Model3::scsi_r(int reg) {
    switch (reg) {
    case 0x0c: scsi.istat &= ~1; return scsi.dstat; // reading DSTAT clears the DMA interrupt flag
    case 0x10: case 0x11: case 0x12: case 0x13: return uint8_t(scsi.dsa >> ((reg - 0x10) * 8));
    case 0x14: scsi_irq = false; update_irq(); return scsi.istat;
    case 0x2c: case 0x2d: case 0x2e: case 0x2f: return uint8_t(scsi.dsp >> ((reg - 0x2c) * 8));
    case 0x38: return scsi.dmode;
    case 0x39: return scsi.dien;
    case 0x3b: return scsi.dcntl;
    default: return reg < 0x60 ? scsi.regs[reg] : 0;
    }
}

void Model3::scsi_w(int reg, uint8_t v) {
    if (reg < 0x60) scsi.regs[reg] = v;
    switch (reg) {
    case 0x10: case 0x11: case 0x12: case 0x13: {
        int sh = (reg - 0x10) * 8;
        scsi.dsa = (scsi.dsa & ~(0xffu << sh)) | (uint32_t(v) << sh);
        break;
    }
    case 0x14: scsi.istat = v; break;
    case 0x2c: case 0x2d: case 0x2e: case 0x2f: {
        int sh = (reg - 0x2c) * 8;
        scsi.dsp = (scsi.dsp & ~(0xffu << sh)) | (uint32_t(v) << sh);
        if (reg == 0x2f) {
            scsi.halted = false;
            if (!(scsi.dmode & 1)) scsi_exec(); // not manual-start mode: run now
        }
        break;
    }
    case 0x38: scsi.dmode = v; break;
    case 0x39: scsi.dien = v; break;
    case 0x3b:
        // start DMA (0x04) or single step (0x10): one instruction, then the
        // single-step interrupt. The game steps through its script so, one
        // memory move per interrupt, checking the DSP advanced by 12 bytes
        // (its handler at 0x89820). MAME does the same for either bit.
        scsi.dcntl = v;
        if ((v & 0x14) && !scsi.halted) {
            scsi_runs++;
            scsi_step();
            scsi.istat |= 3; scsi.dstat |= 8;
            scsi_irq = true; update_irq();
        }
        break;
    }
}

void Model3::scsi_exec() {
    scsi_runs++;
    for (int n = 0; n < 10000 && scsi_step(); n++) {}
}

bool Model3::scsi_step() {
    if (scsi.halted) return false;
    auto fetch = [&]() { uint32_t w = bswap32(cpu.bus->r32(scsi.dsp)); scsi.dsp += 4; return w; };
    uint32_t dcmd = fetch();
    uint32_t op = dcmd >> 24;
    if ((op & 0xfe) == 0xc0) { // memory move
        uint32_t src = fetch(), dst = fetch();
        real3d_dma(src, dst, dcmd & 0xffffff, true);
    } else if ((op & 0xf8) == 0x98) { // INT
        scsi.dsps = fetch();
        scsi.istat |= 1; scsi.dstat |= 4;
        scsi_irq = true; update_irq();
        scsi.halted = true;
    } else if ((op & 0xf8) == 0x80 || (op & 0xf8) == 0x88 || (op & 0xf8) == 0x90) {
        // jump / call / return: the phase test against bus phase 0, the data
        // test not wired (MAME: a disabled test passes as "wanted")
        bool wanted = (dcmd & 0x00080000) != 0;
        bool ptest = wanted;
        if (dcmd & 0x00020000) ptest = ((dcmd >> 24) & 7) == 0;
        bool taken = ptest == wanted;
        if ((op & 0xf8) == 0x90) { if (taken) scsi.dsp = scsi.temp; else fetch(); return true; }
        if (taken) {
            int32_t dest = int32_t(fetch());
            if (dcmd & 0x00800000) { if (dest & 0x800000) dest |= int32_t(0xff000000); dest += int32_t(scsi.dsp); }
            if ((op & 0xf8) == 0x88) scsi.temp = scsi.dsp;
            scsi.dsp = uint32_t(dest);
        } else fetch();
    } else {
        fprintf(stderr, "53c810: unsupported SCRIPTS op %08x at %08x\n", dcmd, scsi.dsp - 4);
        scsi.halted = true;
        return false;
    }
    return !scsi.halted;
}

void Model3::real3d_dma(uint32_t src, uint32_t dst, uint32_t len, bool swap) {
    dma_words += len / 4;
    static const bool dma_log = getenv("M3_DMA_LOG") != nullptr;   // debug: every DMA, its source as a ROM offset (stage 9: what a course reads)
    if (dma_log) {
        // where the source is: RAM, the fixed CROM, or the banked CROM (offset in crom_bank.bin)
        char where[64];
        uint32_t b1 = (~crom_bank_reg) & 0xf, b2 = (~crom_bank2_reg) & 0xf;
        if (src >= 0xc3000000 && src < 0xc3800000) snprintf(where, sizeof where, "bank %07x", unsigned(b2 * 0x800000 + (src - 0xc3000000)));
        else if (src >= 0xff800000) snprintf(where, sizeof where, "crom %06x", unsigned(src - 0xff800000));
        else if (src >= 0xff000000) snprintf(where, sizeof where, "bank %07x", unsigned((cfg.rombank2 ? b2 : b1) * 0x800000 + (src - 0xff000000)));
        else snprintf(where, sizeof where, "ram %08x", src);
        fprintf(stderr, "dma f%llu %s -> %08x len %u\n", (unsigned long long)frame, where, dst, len);
        if ((dst >> 24) == 0x90 && (dst & 0xff) == 0)
            for (uint32_t i = 0; i < len; i += 12) {
                uint32_t w0 = cpu.bus->r32(src + i), w1 = cpu.bus->r32(src + i + 4);
                if (swap) { w0 = bswap32(w0); w1 = bswap32(w1); }
                fprintf(stderr, "vromtex f%llu %06x %08x\n", (unsigned long long)frame, w0, w1);
            }
    }
    auto rd = [&](uint32_t addr) { uint32_t w = cpu.bus->r32(addr); return swap ? bswap32(w) : w; };
    switch (dst >> 24) {
    case 0x88: display_list_end(); break;
    case 0x8c: { uint32_t d = (dst & 0xffffff) / 4; if (len) real3d.touch(Real3D::CULLING, d, d + (len + 3) / 4); for (uint32_t i = 0; i < len; i += 4, src += 4) if (d < real3d.culling_ram.size()) real3d.culling_ram[d++] = rd(src); break; }
    case 0x8e: { uint32_t d = (dst & 0xffffff) / 4; if (len) real3d.touch(Real3D::DISPLAY_LIST, d, d + (len + 3) / 4); for (uint32_t i = 0; i < len; i += 4, src += 4) if (d < real3d.display_list_ram.size()) real3d.display_list_ram[d++] = rd(src); break; }
    case 0x90:
        if ((dst & 0xff) == 0)
            for (uint32_t i = 0; i < len; i += 12) {
                uint32_t addr = rd(src + i), header = rd(src + i + 4);
                if (addr < real3d.vrom_words) real3d.upload_texture(header, real3d.vrom + addr);
            }
        break;
    case 0x94:
        for (uint32_t i = 0; i < len; i += 4, src += 4)
            if (real3d.texture_fifo_pos < real3d.texture_fifo.size()) real3d.texture_fifo[real3d.texture_fifo_pos++] = rd(src);
        break;
    case 0x98: { uint32_t d = (dst & 0xffffff) / 4; if (len) real3d.touch(Real3D::POLYGON, d, d + (len + 3) / 4); for (uint32_t i = 0; i < len; i += 4, src += 4) if (d < real3d.polygon_ram.size()) real3d.polygon_ram[d++] = rd(src); break; }
    case 0x9c: break;
    default:
        if (log_budget) { log_budget--; fprintf(stderr, "real3d dma to %08x (%u bytes)\n", dst, len); }
        break;
    }
}

// ---- the Real3D's DMA engine, Step 2.x (MAME real3d_dma_r / real3d_dma_w).
// Offsets are 64-bit words from 0xC2000000; values little-endian (PCI).

uint64_t Model3::dma_r(int off, uint64_t mask) {
    switch (off) {
    case 1: {
        io_reads--;   // a pure status read: the poll-loop skip may wait on it (until wake_at)
        uint32_t busy = cpu.cycles < dma.busy_until ? 0x80000000u : 0;
        return (uint64_t(dma.irq) << 24) | (uint64_t(dma.endian) << 8) | busy;
    }
    case 2:
        if (mask & 0xffffffffull) return dma.data;
        break;
    }
    if (log_budget) { log_budget--; fprintf(stderr, "real3d dma read %d mask %016llx (pc %08x)\n", off, (unsigned long long)mask, cpu.s.pc); }
    return 0;
}

void Model3::dma_w(int off, uint64_t data, uint64_t mask) {
    switch (off) {
    case 0:
        if (mask >> 32) { dma.source = bswap32(uint32_t(data >> 32)); return; }
        if (mask & 0xffffffffull) { dma.dest = bswap32(uint32_t(data)); return; }
        break;
    case 1:
        if (mask >> 32) { // length in words: run it
            uint32_t len = bswap32(uint32_t(data >> 32)) * 4;
            dma_runs++;
            real3d_dma(dma.source, dma.dest, len, !(dma.endian & 0x80));
            dma.irq |= 1;
            scsi_irq = true; update_irq();
            return;
        }
        if (mask & 0x0000000000ff0000ull) { // acknowledge
            if (data & 0x10000) dma.irq &= ~1;
            return;
        }
        if (mask & 0x000000000000ff00ull) { dma.endian = uint8_t(data >> 8); return; }
        break;
    case 2:
        if (mask >> 32) { // command
            uint32_t cmd = bswap32(uint32_t(data >> 32));
            if (cmd & 0x20000000) dma.data = bswap32(real3d_pci_id);
            else if ((cmd & 0x80000000) && real3d_pingpong) // register 0: all ones but the ping-pong bit; the others: all ones
                dma.data = (cmd & 0xfc) || pingpong ? 0xffffffffu : bswap32(~0x02000000u);
            else if (cmd & 0x80000000) { dma.status ^= 0xffffffffu; dma.data = dma.status; }
            dma.busy_until = cpu.cycles + cpu_hz / 20000; // 50 us
            cpu.wake_at = dma.busy_until;                  // a poll loop on the status wakes then
            return;
        }
        if (mask & 0xffffffffull) { dma.data = 0xffffffffu; return; }
        return;
    }
    if (log_budget) { log_budget--; fprintf(stderr, "real3d dma write %d = %016llx mask %016llx (pc %08x)\n", off, (unsigned long long)data, (unsigned long long)mask, cpu.s.pc); }
}

// ---- the 315-5881's registers at 0xF01A0000 (MAME iomap_64be): 16-bit
// registers at byte offsets 0x00 (ready), 0x10 (address low), 0x12 (address
// high), 0x18 (sub-key), 0x1C (decrypted data)

uint64_t Model3::crypt_r(uint32_t off, uint64_t mask) {
    uint64_t r = 0;
    for (int lane = 0; lane < 4; lane++) {
        int sh = 48 - lane * 16;
        if (!((mask >> sh) & 0xffff)) continue;
        uint32_t reg = (off & ~7u) + uint32_t(lane) * 2;
        uint16_t v = 0;
        if (reg == 0x00) v = crypt.ready_r();
        else if (reg == 0x1c) v = crypt.decrypt_be_r();
        r |= uint64_t(v) << sh;
    }
    return r;
}

void Model3::crypt_w(uint32_t off, uint64_t data, uint64_t mask) {
    for (int lane = 0; lane < 4; lane++) {
        int sh = 48 - lane * 16;
        if (!((mask >> sh) & 0xffff)) continue;
        uint32_t reg = (off & ~7u) + uint32_t(lane) * 2;
        uint16_t v = uint16_t(data >> sh);
        if (reg == 0x10) crypt.addrlo_w(v);
        else if (reg == 0x12) crypt.addrhi_w(v);
        else if (reg == 0x18) crypt.subkey_be_w(v);
    }
}

void Model3::display_list_end() {
    real3d.flush_texture_fifo();
    real3d.frames++;
    frame_3d_ready = true;
    if (on_3d_frame) on_3d_frame();
}

} // namespace m3
