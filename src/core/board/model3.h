// The Sega Model 3 board (our code; the hardware as MAME 0.289's
// sega/model3.cpp models it, BSD-3-Clause, R. Belmont, Ville Linde).
// Started from Reel603's Step 1.0 board (ours); here for Step 2.1
// (Daytona USA 2) first, Step 1.5 (Scud Race Plus) later. TECHNICAL.md 2.
#pragma once
#include "../cpu/ppc.h"
#include "../platform/rom_file.h"
#include <cstdlib>
#include <deque>
#include <memory>
#include "devices.h"
#include "real3d.h"
#include "sega5881.h"
#include "comm.h"
#include "../sound/sound_board.h"
#include "../sound/dsb2.h"
#include "../sound/dsbz80.h"
#include "drive_board.h"
#include "board_hooks.h"
#include <cstdint>
#include <string>
#include <vector>
#include <functional>
#include <memory>
#include <map>
namespace rec { class Jit; }

namespace m3 {

// What differs between the games, from data/<set>/romset.json (romtool).
struct Config {
    std::string set;          // MAME set name (the game's table)
    int step = 0x21;          // BCD board step: 0x10, 0x15, 0x20, 0x21
    uint32_t cpu_hz = 166000000;
    uint32_t key_5881 = 0;    // 315-5881 key; 0: no such chip
    bool rombank2 = false;    // the second banked ROM window at 0xC3000000 (Daytona 2)
    std::string music;        // "dsb2" or "dsbz80"
    uint32_t scsi_base = 0xf9000000; // the 53C810 (Step 1.x): romset.json's "scsi" (MAME's
                                     // init_*: 0xC1000000 on Scud Plus, Le Mans 24, Lost World)
    bool mpc106 = false;      // the MPC106 bridge on Step 1.x (romsets.json "bridge": "mpc106";
                              // MAME's m_step15_with_mpc106: init_bass, init_vs215, init_vs29815)
    bool load(const std::string& dir, std::string& err);
};

struct Inputs {
    // active-low bytes as the board sees them (TECHNICAL.md 3a)
    uint8_t in0 = 0xff;   // coin1 0x01, coin2 0x02, test 0x04, service 0x08, start1 0x10, start2 0x20
    uint8_t in1 = 0xff;   // 0x20 = EEPROM data out (filled in), service B 0x40, test B 0x80
    uint8_t in2 = 0xff;   // Daytona 2: VIEW 0x01, shift up 0x40, shift down 0x80
    uint8_t in3 = 0xff;
    uint8_t dsw = 0xff;
    // the analog channels (Daytona 2: 0 steering, 1 accelerator, 2 brake)
    uint8_t analog[8] = {0x80, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80};
};

class Model3 : public ppc::Bus {
public:
    // timing (MAME: 16 MHz pixel clock, 656 x 424 total, 496 x 384 visible)
    static constexpr int LINES = 424;
    static constexpr int VISIBLE_LINES = 384;
    static constexpr double FRAME_HZ = 16000000.0 / (656.0 * 424.0); // 57.52
    static constexpr uint32_t BUS_HZ = 66000000;                     // every step

    Config cfg;
    uint32_t cpu_hz = 166000000;
    uint32_t cycles_per_line = 0;   // CPU cycles (= instructions) per scan line

    ppc::Cpu cpu;
    Real3D real3d;
    Inputs inputs;
    Eeprom93C46 eeprom;
    Rtc72421 rtc;
    JtagTap tap;
    Io5649 io;
    Sega5881 crypt;
    CommBoard comm;                 // 0xC0000000 (Step 1.5 and later)

    std::vector<uint8_t> ram = std::vector<uint8_t>(0x800000);
    std::vector<uint8_t> crom;        // 8 MB, fixed window
    plat::RomFile crom_bank;          // 128 MB: 16 banks of 8 MB, mapped from crom_bank.bin (read only)
    std::vector<uint8_t> backup = std::vector<uint8_t>(0x20000, 0xff);
    std::vector<uint8_t> crypt_ram = std::vector<uint8_t>(0x20000); // 0xF0180000 (Step 2.x)
    plat::RomFile vrom;               // MAME's m_vrom: 16M 32-bit words, little-endian, mapped from vrom.bin (read only)
    // tile generator memories, big-endian bytes as the CPU writes them
    std::vector<uint8_t> char_ram = std::vector<uint8_t>(0x100000);
    std::vector<uint8_t> tile_ram = std::vector<uint8_t>(0x8000);
    std::vector<uint8_t> palette_ram = std::vector<uint8_t>(0x20000);
    uint64_t vid_reg0 = 0;
    uint16_t layer_priority = 0;
    uint32_t layer_mod1 = 0, layer_mod2 = 0;
    uint64_t layer_scroll[2] = {};
    // the tile generator takes the CPU's writes only so fast (TECHNICAL 5
    // "The tile generator's slow writes"): with this set, a write waits for
    // the one before it. Off: writes take no time. A game sets it (every
    // frame or once), and keeps it: the board's timing depends on it
    bool tile_wait = false;
    void tile_write_wait(bool fetched, uint64_t mask);
    uint64_t tile_free = 0;         // the CPU cycle the chip can take the next write at
    // the Real3D's status as the board has it (Step 2.x; TECHNICAL 5 "The
    // Real3D's ping-pong bit"): register 0's bit 25 changes once a frame, at
    // the line the tile generator's register 0x08 holds, and the other bits
    // stand still. Off: MAME's stand-in, every bit inverted at every read
    bool real3d_pingpong = false;
    static constexpr int PINGPONG_LINE = 238;   // most games' value (until the game writes one)
    int pingpong_line = PINGPONG_LINE;
    bool pingpong = false;

    uint64_t frame = 0;
    std::vector<uint32_t>* pc_samples = nullptr;   // debug: the PC after each run slice (cab603_headless --pc-hist)
    bool pc_samples_cycles = false;                // debug: and the cycle count (low 32 bits) after each
    // the state dump (F10 in the window): with profile set, run_frame adds its
    // seconds by part (the main CPU; the sound board; the music boards, the
    // game's music included; the game's own effects, BoardHooks::add_effects)
    struct Profile { double cpu = 0, sound = 0, music = 0, extra = 0; uint64_t frames = 0; };
    bool profile = false;
    Profile prof;
    int line = 0;
    bool log_io = false;
    bool halted = false;            // debugging: run_frame returns at once (set by a breakpoint)

    // the ROMs of one set: data/<set>/ (tools/romtool.py)
    bool load(const std::string& dir, std::string& err);
    // EEPROM and backup SRAM (DIR/eeprom.bin, backup.bin); call before reset()
    bool load_nvram(const std::string& dir);
    void save_nvram(const std::string& dir);
    bool frame_3d_ready = false;   // a display list ended since the flag was cleared
    void reset();
    // as switching the cabinet off and on: memories cleared (not the
    // EEPROM, backup RAM or ROMs), then reset()
    void power_on();
    // a new EEPROM (no settings written yet) made LINK ID SINGLE: the game
    // runs unseen until it has written its defaults (LINK ID MASTER, which
    // waits for linked cabinets forever), then SINGLE (record +18, both
    // games) and power on again (TECHNICAL 16). Nothing done when the EEPROM
    // holds settings. False if the game wrote none.
    bool single_if_new(std::string& err);
    // the recompiler (src/recomp): hot code translated on a thread of its own
    std::shared_ptr<rec::Jit> jit;
    void enable_recompiler();
    std::map<uint32_t, uint64_t>* io_hist = nullptr;   // debug: device accesses by 4 KB page (reads | 1)
    void run_frame();               // one video frame (424 lines)
    // called when the Real3D's display list ends (a 3D frame is complete)
    std::function<void()> on_3d_frame;

    // the sound board (ours, beside the main board) and its output
    SoundBoard sound;
    float sfx_volume = 1.0f;         // the sound board's share of the mix (the player's setting)
    float engine_volume = -1.0f;     // the player's engine's own share (BoardHooks::engine_samples); below 0: with the rest
    float voice_volume = -1.0f;      // the voices' own share (BoardHooks::voice_samples; 1: the game's level times its gain, 2 at most); below 0: with the rest
    Dsb2 dsb;                        // the music board (sets whose romset.json says "music": "dsb2")
    DsbZ80 dsbz;                     // or the Z80 one (Scud Race: "dsbz80")
    DriveBoard drive;                // the force feedback board (drive_prog.bin; TECHNICAL 9c)
    bool drive_reply = false;        // M3_DRIVE_REPLY: its answers reach the game (port D); off until checked
    // what the game adds (board_hooks.h): set before load(); none = the board alone
    std::shared_ptr<BoardHooks> hooks;
    bool sound_enabled = true;
    std::vector<int16_t> audio;      // stereo 44.1 kHz, filled by run_frame, drained by the app
    double sample_acc = 0;
    // the sound boards on a thread of their own (TECHNICAL "The sound on its own
    // thread"): they run frame N while the main CPU runs frame N+1; the main CPU's
    // bytes reach them at the same line one frame later, their replies reach the main
    // CPU at the same line two frames later. Idle outside run_frame, so everything
    // else may touch them between frames. Off: M3_SOUND_INLINE=1 (the old way, as MAME).
    bool sound_thread = !std::getenv("M3_SOUND_INLINE");
    Model3();
    ~Model3();

    // ppc::Bus
    uint8_t  io_r8(uint32_t a) override;
    uint16_t io_r16(uint32_t a) override;
    uint32_t io_r32(uint32_t a) override;
    uint64_t io_r64(uint32_t a) override;
    void io_w8(uint32_t a, uint8_t v) override;
    void io_w16(uint32_t a, uint16_t v) override;
    void io_w32(uint32_t a, uint32_t v) override;
    void io_w64(uint32_t a, uint64_t v) override;

    uint8_t irq_enable_value() const { return irq_enable; }
    uint8_t irq_state_value() const { return irq_state; }
    // statistics for the headless tool
    uint64_t unknown_reads = 0, unknown_writes = 0;
    uint64_t scsi_runs = 0, dma_words = 0, dma_runs = 0, crypt_reads = 0;
    // the unmapped addresses seen (64 KB pages), for the headless report
    struct UnknownPage { uint32_t page; uint64_t count; uint32_t first_pc, first_addr; };
    std::vector<UnknownPage> unknown_pages;

    // debug (M3_CROM_LOG, stage 9): the banked ROM windows read through the
    // device path; the first frame each 4 KB page of crom_bank.bin was read
    // (0 = never; frame + 1)
    std::vector<uint32_t> crom_touch;

private:
    uint8_t uart_last[2] = {};   // the two bytes sent before (for BoardHooks::sound_byte)
    // the sound thread's state (model3.cpp)
    struct SoundWorker;
    std::unique_ptr<SoundWorker> snd_worker;
    bool snd_async = false;                                // this frame: the sound boards on their thread
    std::vector<std::pair<int, uint8_t>> snd_writes;       // the main CPU's bytes this frame (line, byte)
    std::deque<std::pair<int, uint8_t>> snd_replies_due;   // the sound board's replies for this frame (line, byte)
    std::deque<uint8_t> snd_replies;                       // replies the main CPU may read
    void sound_line(int l, std::vector<int16_t>& out);     // the sound boards run one line's samples into out
    void sound_wait();                                     // the sound thread's frame finished, its output taken
public:
    double snd_wait_s = 0;   // seconds the board waited for the sound thread so far (the slow-play report)
    double snd_work_s = 0;   // seconds the sound thread worked so far (its frames)
private:
    bool uart_ready() const { return snd_async ? !snd_replies.empty() : sound.reply_ready(); }
    uint8_t uart_reply();
    uint64_t read64(uint32_t a, uint64_t mask);
    uint32_t ram_watch = 0, ram_watch_len = 0;   // debug (M3_RAM_WATCH, interpreter only): accesses logged
    uint32_t rom_watch = 0, rom_watch_len = 0; unsigned long long rom_watch_from = 0;   // debug (M3_ROM_WATCH, interpreter only): fixed program ROM reads logged
    void write64(uint32_t a, uint64_t data, uint64_t mask);
    void note_unknown(uint32_t a);
    void set_crom_bank(uint8_t v);
    void set_crom_bank2(uint8_t v);
    void update_irq();
    void set_irq(uint8_t bits, bool on) { if (on) irq_state |= bits; else irq_state &= ~bits; update_irq(); }

    // IRQ controller
    uint8_t irq_enable = 0, irq_state = 0;
    bool scsi_irq = false;
    uint8_t crom_bank_reg = 0;
    size_t crom_off_ff = 0, crom_off_c3 = 0;
    // sound interface (UART)
    bool sound_irq_enable = false;
    uint64_t sound_timer_next = 0;
    // Real3D status toggling
    uint64_t real3d_status = 0;
    bool vblank = false;
    // MPC105 / MPC106
    uint32_t mpc_regs[0x40] = {};
    uint32_t pci_addr = 0;
    int pci_bus = 0, pci_device = 0, pci_function = 0, pci_reg = 0;
    uint32_t real3d_pci_id = 0x178611db;
    uint32_t pci_get();
    void pci_set(uint32_t v);
    // 53C810 (Step 1.x: only what the Real3D DMA uses)
    struct Scsi {
        uint8_t regs[0x60] = {};
        uint32_t dsp = 0, dsps = 0, temp = 0, dsa = 0;
        uint8_t istat = 0, dstat = 0, dmode = 0, dcntl = 0, dien = 0;
        bool halted = true;
    } scsi;
    uint8_t scsi_r(int reg);
    void scsi_w(int reg, uint8_t v);
    void scsi_exec();
    bool scsi_step();   // one SCRIPTS instruction; false when halted
    // the Real3D's own DMA engine (Step 2.x, 0xC2000000; MAME real3d_dma_r/w)
    struct Dma {
        uint32_t source = 0, dest = 0, data = 0, status = 0;
        uint8_t irq = 0, endian = 0;
        uint64_t busy_until = 0;  // CPU cycle the busy bit clears at
    } dma;
    uint64_t dma_r(int off, uint64_t mask);
    void dma_w(int off, uint64_t data, uint64_t mask);
    uint64_t crypt_r(uint32_t off, uint64_t mask);
    void crypt_w(uint32_t off, uint64_t data, uint64_t mask);
    uint8_t crom_bank2_reg = 0;
    void real3d_dma(uint32_t src, uint32_t dst, uint32_t len, bool swap);
    void display_list_end();
};

} // namespace m3
