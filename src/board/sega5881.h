// license:BSD-3-Clause
// copyright-holders:Andreas Naive, Olivier Galibert, David Haywood
// The Sega 315-5881 decryption and decompression chip (Model 3 Step 2.x).
// Adapted from MAME 0.289's 315-5881_crypt.h/.cpp (BSD-3-Clause; full notice
// in sega5881.cpp and THIRD_PARTY.md). The board reads the source words
// through `read` (word address -> 16-bit word).
#pragma once
#include <cstdint>

namespace m3 {

class Sega5881 {
public:
    uint32_t key = 0;                               // the game's key (romset.json key_5881)
    uint16_t (*read)(void* user, uint32_t addr) = nullptr;
    void* user = nullptr;

    void reset();
    // the chip's registers as a 64-bit big-endian CPU sees them (MAME's iomap_64be)
    uint16_t ready_r();
    void addrlo_w(uint16_t data);
    void addrhi_w(uint16_t data);
    void subkey_le_w(uint16_t data);
    void subkey_be_w(uint16_t data);
    uint16_t decrypt_le_r();
    uint16_t decrypt_be_r();

private:
    uint16_t do_decrypt(uint8_t*& base);
    void set_addr_low(uint16_t data);
    void set_addr_high(uint16_t data);
    void set_subkey(uint16_t data);

    bool first_read = false;
    enum { BUFFER_SIZE = 2, LINE_SIZE = 512, FLAG_COMPRESSED = 0x20000 };
    uint8_t buffer_mem[BUFFER_SIZE] = {};
    uint8_t line_a[LINE_SIZE] = {}, line_b[LINE_SIZE] = {};
    uint8_t* buffer = buffer_mem;
    uint8_t* line_buffer = line_a;
    uint8_t* line_buffer_prev = line_b;
    uint32_t prot_cur_address = 0;
    uint16_t subkey = 0, dec_hist = 0;
    uint32_t dec_header = 0;
    bool enc_ready = false;
    int buffer_pos = 0, line_buffer_pos = 0, line_buffer_size = 0, buffer_bit = 0, buffer_bit2 = 0;
    uint8_t buffer2[2]{};
    uint16_t buffer2a = 0;
    int block_size = 0, block_pos = 0, block_numlines = 0, done_compression = 0;

    struct sbox {
        uint8_t table[64];
        int inputs[6];
        int outputs[2];
    };
    static const sbox fn1_sboxes[4][4];
    static const sbox fn2_sboxes[4][4];
    static const int FN1GK = 38;
    static const int FN2GK = 32;
    static const int fn1_game_key_scheduling[FN1GK][2];
    static const int fn2_game_key_scheduling[FN2GK][2];
    static const int fn1_sequence_key_scheduling[20][2];
    static const int fn2_sequence_key_scheduling[16];
    static const int fn2_middle_result_scheduling[16];
    static const uint8_t trees[9][2][32];
    int feistel_function(int input, const struct sbox* sboxes, uint32_t subkeys);
    uint16_t block_decrypt(uint32_t game_key, uint16_t sequence_key, uint16_t counter, uint16_t data);
    uint16_t get_decrypted_16();
    int get_compressed_bit();
    void enc_start();
    void enc_fill();
    void line_fill();
};

} // namespace m3
