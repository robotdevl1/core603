// Small Model 3 board devices: 93C46 serial EEPROM, RTC-72421, the Real3D's
// JTAG TAP, the 315-5649 I/O chip. Our code; behaviour as documented by the
// chips' data sheets and as MAME 0.289 models them (model3_m.cpp,
// 315_5649.cpp, eepromser.cpp; BSD-3-Clause, R. Belmont, Ville Linde et al.).
#pragma once
#include <cstdint>
#include <cstring>
#include <ctime>
#include <cstdio>
#include <cstdlib>

namespace m3 {

// 93C46 in 16-bit mode (64 words): start bit, 2-bit opcode, 6-bit address.
// The states as MAME's eepromser.cpp has them: after a command the chip
// waits for CS to fall before it takes another start bit (the game clocks
// on with DI high after its writes), and a clock in the same write that
// raises CS is not an edge (the board applies DI, CLK, then CS).
struct Eeprom93C46 {
    uint16_t mem[64];
    bool cs = false, clk = false, di = false, dout = true;
    bool write_enabled = false;
    enum State { IN_RESET, WAIT_START, COMMAND, READING, WAIT_DATA, WAIT_DONE } state = IN_RESET;
    int bits = 0, addr = 0, op = 0;
    uint32_t accum = 0, shift = 0;
    bool dirty = false;

    Eeprom93C46() { memset(mem, 0xff, sizeof mem); }
    void set_state(State n) { state = n; dout = n != READING; } // DO pulled up except while reading
    bool raw_log = getenv("M3_LOG_EEPROM_RAW") != nullptr;
    uint64_t now = 0, cs_rise = 0;   // CPU cycles (set by the board)
    void set_cs(bool v) {
        if (v == cs) return;
        if (raw_log) fputs(v ? "[" : "]\n", stderr);
        cs = v;
        if (v) cs_rise = now;
        if (v) { if (state == IN_RESET) set_state(WAIT_START); }
        else set_state(IN_RESET);
    }
    void set_di(bool v) { di = v; }
    void set_clk(bool v) {
        bool rising = v && !clk;
        clk = v;
        if (!rising) return;
        if (raw_log && cs) fputc(di ? '1' : '0', stderr);
        switch (state) {
        case IN_RESET: case WAIT_DONE: break;
        case WAIT_START:
            // a clock within 64 CPU cycles of CS rising is not taken: the
            // game's test-menu save raises CS then clocks once with DI high
            // ~40 cycles later, before its real start bit (~157 cycles).
            // MAME ignores that clock too (same emulated time as the CS edge)
            if (di && now - cs_rise >= 64) { bits = 0; accum = 0; set_state(COMMAND); }
            break;
        case COMMAND:
            accum = (accum << 1) | di;
            if (++bits == 8) command();
            break;
        case READING: {
            int bit = bits++;
            if (bit == 0) shift = uint32_t(mem[addr]) << 16;
            else shift = (shift << 1) | 1;
            dout = (shift >> 31) & 1;
            break;
        }
        case WAIT_DATA:
            shift = (shift << 1) | di;
            if (++bits == 16) {
                if (!write_enabled) { set_state(IN_RESET); break; }
                if (op == 1) mem[addr] = uint16_t(shift);
                else for (auto& w : mem) w = uint16_t(shift); // WRAL
                dirty = true;
                set_state(WAIT_DONE);
            }
            break;
        }
    }
    void command() {
        op = int(accum >> 6) & 3;
        addr = int(accum & 63);
        if (getenv("M3_LOG_EEPROM")) fprintf(stderr, "eeprom cmd op %d addr %02x (we %d)\n", op, addr, int(write_enabled));
        bits = 0;
        switch (op) {
        case 2: shift = 0; set_state(READING); dout = false; break;      // READ: a dummy 0 first
        case 1: shift = 0; set_state(WAIT_DATA); break;                  // WRITE
        case 3:                                                          // ERASE
            if (!write_enabled) { set_state(IN_RESET); break; }
            mem[addr] = 0xffff; dirty = true; set_state(WAIT_DONE); break;
        case 0:
            switch (addr >> 4) {
            case 0: write_enabled = false; set_state(IN_RESET); break;    // EWDS
            case 3: write_enabled = true; set_state(IN_RESET); break;     // EWEN
            case 2:                                                      // ERAL
                if (!write_enabled) { set_state(IN_RESET); break; }
                memset(mem, 0xff, sizeof mem); dirty = true; set_state(WAIT_DONE); break;
            case 1: op = 4; shift = 0; set_state(WAIT_DATA); break;      // WRAL
            }
            break;
        }
    }
};

// RTC-72421: 16 four-bit registers; time read from the host clock.
struct Rtc72421 {
    uint8_t reg[16] = {};
    time_t fixed = 0;   // non-zero: the date and time at power-on, then
                        // advanced by the emulated time (test runs repeat)
    double emulated = 0; // seconds of emulated time (the board sets it)
    struct tm tm = {};
    time_t tm_at = -1;
    uint8_t read(int r) {
        r &= 15;
        time_t t = fixed ? fixed + time_t(emulated) : time(nullptr);
        if (t != tm_at) {
#ifdef _WIN32
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            tm_at = t;
        }   // the game reads it often
        switch (r) {
        case 0: return tm.tm_sec % 10;
        case 1: return tm.tm_sec / 10;
        case 2: return tm.tm_min % 10;
        case 3: return tm.tm_min / 10;
        case 4: return tm.tm_hour % 10;
        case 5: return tm.tm_hour / 10;
        case 6: return tm.tm_mday % 10;
        case 7: return tm.tm_mday / 10;
        case 8: return (tm.tm_mon + 1) % 10;
        case 9: return (tm.tm_mon + 1) / 10;
        case 10: return (tm.tm_year % 100) % 10;
        case 11: return (tm.tm_year % 100) / 10;
        case 12: return tm.tm_wday;
        default: return reg[r];
        }
    }
    void write(int r, uint8_t v) { reg[r & 15] = v & 15; }
};

// The Real3D's JTAG test access port: the game reads the ASIC ID codes.
struct JtagTap {
    // state machine of IEEE 1149.1: next[state][tms]
    static constexpr int8_t next[16][2] = {
        {1, 0}, {1, 2}, {3, 9}, {4, 5}, {4, 5}, {6, 8}, {6, 7}, {4, 8},
        {1, 2}, {10, 0}, {11, 12}, {11, 12}, {13, 15}, {13, 14}, {11, 15}, {1, 2}};
    int state = 0;
    uint64_t ir = 0;
    uint8_t data[32] = {};
    int data_bits = 0;
    int tdo = 0;
    int step = 0x21; // BCD board step (Model3::load sets it)

    void put_bit(int n, int b) {
        int bit = 7 - (n & 7);
        data[n / 8] = uint8_t((data[n / 8] & ~(1 << bit)) | (b << bit));
    }
    void put_id(uint32_t id, int start) {
        for (int i = 31; i >= 0; i--) put_bit(start++, (id >> i) & 1);
    }
    // shift the whole field one bit towards byte 0's LSB, return the bit out
    int shift_out() {
        int carry = 0, outb = 0, i;
        for (i = 0; i < data_bits / 8; i++) {
            outb = data[i] & 1;
            data[i] = uint8_t((data[i] >> 1) | (carry << 7));
            carry = outb;
        }
        if (data_bits & 7) {
            outb = (data[i] >> (8 - (data_bits & 7))) & 1;
            data[i] = uint8_t((data[i] >> 1) | (carry << 7));
        }
        return outb;
    }
    void load_ids() {
        memset(data, 0, sizeof data);
        // the Real3D's chip revisions by board step (MAME tap_set_asic_ids):
        // Jupiter, Mercury, Venus, Earth, Mars, Mars
        static const uint32_t ids[3][6] = {
            {0x116C7057, 0x216C3057, 0x116C4057, 0x216C5057, 0x116C6057, 0x116C6057},   // 1.0
            {0x316C7057, 0x316C3057, 0x216C4057, 0x316C5057, 0x216C6057, 0x216C6057},   // 1.5
            {0x416C7057, 0x416C3057, 0x316C4057, 0x416C5057, 0x316C6057, 0x316C6057}};  // 2.x
        const uint32_t* id = ids[step >= 0x20 ? 2 : step >= 0x15 ? 1 : 0];
        for (int i = 0; i < 6; i++) put_id(id[i], 1 + i * 32 + (i >= 4 ? 1 : 0));
        data_bits = 197;
    }
    void reset() { state = 0; ir = 0; tdo = 0; load_ids(); }
    void write(int tck, int tms, int tdi, int /*trst*/) {
        if (!tck) return;
        state = next[state][tms & 1];
        switch (state) {
        case 3: // Capture-DR
            if (ir == 0x000023fffffffffeull) {
                memset(data, 0, sizeof data);
                data_bits = 41;
                uint64_t v = 0x0040000000ull;
                int n = 0;
                for (int i = 41; i >= 0; i--) put_bit(n++, (v >> i) & 1 ? 1 : 0);
            } else if (ir == 0x00000c631f8c7ffeull) {
                load_ids();
            }
            break;
        case 4: tdo = shift_out(); break; // Shift-DR
        case 10: ir = 1; break;           // Capture-IR
        case 11: tdo = int(ir & 1); ir = (ir >> 1) | (uint64_t(tdi & 1) << 45); break;
        case 15: ir &= 0x3fffffffffffull; break;
        }
    }
};

// 315-5649 I/O: ports A-G, direction register, analog mux (auto-increment).
struct Io5649 {
    uint8_t port_value[7];
    uint8_t port_config = 0xff;
    uint8_t mode = 0;
    int analog_channel = 0;
    // inputs supplied by the board
    uint8_t in_port[7];
    uint8_t analog[8];
    uint8_t (*port_in_cb)(void*, int) = nullptr;
    const uint8_t* analog_src = nullptr; // the board's live analog inputs (else `analog`)
    void (*port_out_cb)(void*, int, uint8_t) = nullptr;
    void* user = nullptr;

    Io5649() { memset(port_value, 0xff, sizeof port_value); memset(in_port, 0xff, sizeof in_port); memset(analog, 0x80, sizeof analog); }
    uint64_t log_from = ~0ull, log_until = 0, *log_frame = nullptr;
    uint8_t read(int off) {
        uint8_t v = read_(off);
        if (log_frame && *log_frame >= log_from && *log_frame <= log_until)
            fprintf(stderr, "io r %02x = %02x (A=%02x cfg=%02x) frame %llu\n", off, v, port_value[0], port_config, (unsigned long long)*log_frame);
        return v;
    }
    uint8_t read_(int off) {
        switch (off) {
        case 0: case 1: case 2: case 3: case 4: case 5: case 6:
            if ((port_config >> off) & 1) return port_in_cb ? port_in_cb(user, off) : in_port[off];
            return port_value[off];
        case 0x0d: return 0x0c; // RS-422 status: nothing connected
        case 0x0f: { uint8_t v = (analog_src ? analog_src : analog)[analog_channel]; analog_channel = (analog_channel + 1) & 7; return v; }
        default: return 0xff;
        }
    }
    void write(int off, uint8_t v) {
        if (log_frame && *log_frame >= log_from && *log_frame <= log_until)
            fprintf(stderr, "io w %02x = %02x frame %llu\n", off, v, (unsigned long long)*log_frame);
        switch (off) {
        case 0: case 1: case 2: case 3: case 4: case 5: case 6:
            port_value[off] = v;
            if (port_out_cb) port_out_cb(user, off, v);
            break;
        case 0x08: port_config = v; break;
        case 0x0e: mode = v; break;
        case 0x0f: analog_channel = v & 7; break;
        }
    }
};

} // namespace m3
