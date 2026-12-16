#pragma once
// Sprite table + blitter for captured original-renderer frames.
// Character-only frames store a RGB565 plane followed by an 8-bit alpha plane
// (3 B/px total) with their native
// 600x500 scene bbox; full-scene frames (exit/switch) store plain RGB565.
// All stored at 0.4x native; blitted at 2x into board space (scene*0.8).
#include <stdint.h>
#include "orig_bear.h"

struct SpriteFrame {
    uint32_t offset;
    uint16_t w, h;          // stored pixels
    uint16_t sx, sy;        // native scene bbox origin (full-scene: 0,0)
    uint8_t alpha;          // 1 = has alpha channel
    uint8_t full;           // 1 = covers whole scene
};
struct SpriteSeq {
    const SpriteFrame *frames;
    uint8_t count;
    uint8_t enter_idx;      // frame shown during enter
    uint8_t cycle_begin, cycle_end;   // loop range (inclusive)
    uint8_t exit_idx;
    uint32_t enter_ms, cycle_ms, exit_ms;
};

enum SeqId {
    SEQ_EXIT = 0, SEQ_SWITCH, SEQ_FISHING,
    SEQ_PHONE, SEQ_SLEEP, SEQ_TEA, SEQ_BOBA, SEQ_NOODLE, SEQ_DRUMSTICK,
    SEQ_WHISTLE, SEQ_NOSEPICK, SEQ_CHEEKRUB, SEQ_STRETCH, SEQ_MAKEUP,
    SEQ_CHAIR_PINK, SEQ_CHAIR_GRAY,
    SEQ_COUNT,
};

// The shared switch sequence runs in reverse for Bubu -> Yier.
uint32_t sprite_switch_index(uint32_t elapsed, uint32_t duration, uint32_t count, bool reverse);
bool sprites_mount();
bool sprite_fast_blit(uint16_t *buf, int character, int frame);
uint32_t sprite_fast_sequence_count(int character, SeqId seq);
uint32_t sprite_fast_sequence_hold(int character, SeqId seq);
uint32_t sprite_fast_sequence_index(int character, SeqId seq, uint32_t time_ms);
bool sprite_fast_head(int character, int frame, float *x, float *y, float *rx, float *ry);
int sprite_fast_key_frame(const char *code);
const SpriteSeq *sprite_seq(int character, SeqId id);   // nullptr if absent
// Blit into either a 240x240 or 480x480 scene buffer.
void sprite_blit(uint16_t *buf, const SpriteFrame &f, float alpha = 1.0f, int size = 480);
// pick frame index for elapsed ms within an idle sequence
uint8_t sprite_frame_for(const SpriteSeq &s, uint32_t elapsed, bool exiting);
