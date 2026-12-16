#include "pet_sprites.h"
#define SPRITES_MANIFEST_IMPL
#include "sprites_manifest.h"
#include <esp_partition.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "fast_frames.h"
#ifdef ESP_PLATFORM
#include "miniz.h"
#else
#include <zlib.h>
#endif


static const uint8_t *assets_ptr = nullptr;
static const FastFramesHeader *fast_header = nullptr;
static esp_partition_mmap_handle_t mmap_handle;

uint32_t sprite_switch_index(uint32_t elapsed, uint32_t duration, uint32_t count, bool reverse) {
    if (!count || !duration) return 0;
    uint32_t index = elapsed >= duration ? count - 1 : (uint64_t)elapsed * count / duration;
    return reverse ? count - 1 - index : index;
}

bool sprites_mount() {
    if (assets_ptr) return true;
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "assets");
    if (!part) {
        ESP_LOGE("YierBubu", "assets partition missing");
        return false;
    }
    esp_err_t err = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA,
                                       (const void **)&assets_ptr, &mmap_handle);
    if (err != ESP_OK) {
        ESP_LOGE("YierBubu", "assets mmap failed: %d", err);
        return false;
    }
    ESP_LOGI("YierBubu", "mapped %u bytes of sprite storage", (unsigned)part->size);
    if (part->size >= FAST_FRAMES_OFFSET + sizeof(FastFramesHeader)) {
        const auto *header = reinterpret_cast<const FastFramesHeader *>(assets_ptr + FAST_FRAMES_OFFSET);
        if (memcmp(header->magic, "YIERFRM3", 8) == 0 && header->width == FAST_FRAME_WIDTH &&
            header->height == FAST_FRAME_HEIGHT && header->characters == 2 &&
            header->frames_per_character == FAST_FRAMES_PER_CHARACTER && header->frame_bytes == FAST_FRAME_BYTES &&
            header->total_bytes >= sizeof(FastFramesHeader) && header->total_bytes <= part->size - FAST_FRAMES_OFFSET) {
            fast_header = header;
            ESP_LOGI("YierBubu", "compressed animation frames available (%u bytes)", (unsigned)header->total_bytes);
        } else {
            ESP_LOGW("YierBubu", "fast frames missing; using software rendering");
        }
    }
    return true;
}

static uint16_t *base_pixels = nullptr;
static int base_character = -1, base_slot = -1;
static bool decode_fast(uint16_t *buf, const FastFrameIndex &entry) {
    const uint32_t size = entry.size & 0x7fffffffu;
    if (!size || entry.offset < sizeof(FastFramesHeader) || entry.offset > fast_header->total_bytes ||
        size > fast_header->total_bytes - entry.offset) return false;
    const uint8_t *src = reinterpret_cast<const uint8_t *>(fast_header) + entry.offset;
#ifdef ESP_PLATFORM
    return tinfl_decompress_mem_to_mem(buf, FAST_FRAME_BYTES, src, size, TINFL_FLAG_PARSE_ZLIB_HEADER) == FAST_FRAME_BYTES;
#else
    uLongf decoded = FAST_FRAME_BYTES;
    return uncompress(reinterpret_cast<Bytef *>(buf), &decoded, src, size) == Z_OK && decoded == FAST_FRAME_BYTES;
#endif
}
bool sprite_fast_blit(uint16_t *buf, int character, int frame) {
    if (!fast_header || !buf || character < 0 || character > 1 || frame < 0 || frame >= (int)FAST_FRAMES_PER_CHARACTER) return false;
    const FastFrameIndex &entry = fast_header->frames[character * FAST_FRAMES_PER_CHARACTER + frame];
    if (!(entry.size & 0x80000000u)) return decode_fast(buf, entry);
    if (frame < (int)FAST_SEQUENCE_BASE) return false;
    const int seq = (frame - FAST_SEQUENCE_BASE) / FAST_SEQUENCE_SLOTS;
    const int slot = seq <= SEQ_SWITCH ? 63 : (seq == SEQ_FISHING ? 62 : 61);
    if (!base_pixels) base_pixels = static_cast<uint16_t *>(malloc(FAST_FRAME_BYTES));
    if (!base_pixels) return false;
    if (character != base_character || slot != base_slot) {
        const FastFrameIndex &base = fast_header->frames[character * FAST_FRAMES_PER_CHARACTER + FAST_SEQUENCE_BASE + slot];
        if (!decode_fast(base_pixels, base)) return false;
        base_character = character; base_slot = slot;
    }
    if (!decode_fast(buf, entry)) return false;
    uint32_t *dest = reinterpret_cast<uint32_t *>(buf);
    const uint32_t *base = reinterpret_cast<const uint32_t *>(base_pixels);
    for (uint32_t i = 0; i < FAST_FRAME_BYTES / 4; ++i) dest[i] ^= base[i];
    return true;
}
uint32_t sprite_fast_sequence_count(int character, SeqId seq) {
    if (!fast_header || character < 0 || character > 1 || seq < 0 || seq >= (int)FAST_SEQUENCE_COUNT) return 0;
    uint32_t n = fast_header->sequences[character * FAST_SEQUENCE_COUNT + seq].count;
    return n <= FAST_SEQUENCE_SLOTS ? n : 0;
}
uint32_t sprite_fast_sequence_hold(int character, SeqId seq) {
    return sprite_fast_sequence_count(character, seq) ? fast_header->sequences[character * FAST_SEQUENCE_COUNT + seq].hold_ms : 0;
}
uint32_t sprite_fast_sequence_index(int character, SeqId seq, uint32_t time_ms) {
    uint32_t n = sprite_fast_sequence_count(character, seq);
    if (!n) return 0;
    const auto &m = fast_header->sequences[character * FAST_SEQUENCE_COUNT + seq];
    uint32_t i = 0;
    while (i + 1 < n && m.timestamps[i + 1] <= time_ms) ++i;
    return i;
}

bool sprite_fast_head(int character, int frame, float *x, float *y, float *rx, float *ry) {
    if (!fast_header || character < 0 || character > 1 || frame < 0 ||
        frame >= (int)FAST_FRAMES_PER_CHARACTER || !x || !y || !rx || !ry) return false;
    const auto &head = fast_header->frames[character * FAST_FRAMES_PER_CHARACTER + frame].head;
    *x = head.center_x; *y = head.center_y; *rx = head.radius_x; *ry = head.radius_y;
    return head.radius_x > 1 && head.radius_y > 1;
}

int sprite_fast_key_frame(const char *code) {
    const KeyPlacement *key = keyForCode(code);
    if (!key) return -1;
    for (uint32_t i = 0; i < FAST_KEY_COUNT; ++i)
        if (key->code == FAST_KEY_CODES[i]) return static_cast<int>(FAST_KEY_BASE + i);
    return -1;
}

const SpriteSeq *sprite_seq(int character, SeqId id) {
    if (id == SEQ_CHAIR_PINK || id == SEQ_CHAIR_GRAY || id == SEQ_EXIT || id == SEQ_SWITCH) {
        // exit/switch captured per character too; chairs shared
    }
    const SpriteSeq &s = SPR_SEQS[character ? 1 : 0][id];
    return s.count ? &s : nullptr;
}

uint8_t sprite_frame_for(const SpriteSeq &s, uint32_t elapsed, bool exiting) {
    if (exiting) return s.exit_idx;
    if (elapsed < s.enter_ms) return s.enter_idx;
    if (s.cycle_ms == 0 || s.cycle_end < s.cycle_begin) return s.enter_idx;
    uint32_t phase = (elapsed - s.enter_ms) % s.cycle_ms;
    uint32_t n = s.cycle_end - s.cycle_begin + 1;
    return (uint8_t)(s.cycle_begin + phase * n / s.cycle_ms);
}

void sprite_blit(uint16_t *buf, const SpriteFrame &f, float alpha, int size) {
    if (!assets_ptr || fast_header) return;
    if (size != 240 && size != 480) return;
    const uint8_t *src = assets_ptr + f.offset;
    const int scale = size / 240;
    int bx = f.sx * 2 * scale / 5;
    int by = 20 * scale + f.sy * 2 * scale / 5;
    int bw = f.w * scale, bh = f.h * scale;
    // Asset builder stores a contiguous RGB565 plane followed by an A8 plane.
    const uint8_t *alpha_plane = f.alpha ? src + f.w * f.h * 2 : nullptr;
    for (int dy = 0; dy < bh; dy++) {
        int y = by + dy;
        if (y < 0 || y >= size) continue;
        const int source_y = dy / scale;
        const uint8_t *row = src + source_y * f.w * 2;
        for (int dx = 0; dx < bw; dx++) {
            int x = bx + dx;
            if (x < 0 || x >= size) continue;
            const int source_x = dx / scale;
            const uint8_t *p = row + source_x * 2;
            uint16_t v = (uint16_t)(p[0] | (p[1] << 8));
            float a = alpha;
            if (alpha_plane) a *= alpha_plane[source_y * f.w + source_x] / 255.0f;
            if (a <= 0.004f) continue;
            uint16_t &d = buf[y * size + x];
            if (a >= 0.996f) {
                d = v;
            } else {
                int sr = (v >> 8) & 0xF8, sg = (v >> 3) & 0xFC, sb = (v << 3) & 0xF8;
                int dr = (d >> 8) & 0xF8, dg = (d >> 3) & 0xFC, db = (d << 3) & 0xF8;
                int r = (int)(sr * a + dr * (1 - a));
                int g = (int)(sg * a + dg * (1 - a));
                int b = (int)(sb * a + db * (1 - a));
                d = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
            }
        }
    }
}
