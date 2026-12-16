// Generate compressed, directly displayable frames from the existing renderer.
// The output is for the device owner's personal use.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <memory>
#include <vector>
#include <zlib.h>
#include "esp_partition.h"
#include "canvas2d.h"
#include "fast_frames.h"
#include "orig_bear.h"
#include "orig_devices.h"
#include "pet_logic.h"
#include "pet_sprites.h"

static std::vector<uint8_t> asset_data;
static esp_partition_t host_partition;

const esp_partition_t *esp_partition_find_first(int, esp_partition_subtype_t, const char *) {
    host_partition.size = asset_data.size();
    return &host_partition;
}
esp_err_t esp_partition_mmap(const esp_partition_t *, size_t offset, size_t size, int,
                             const void **out_ptr, esp_partition_mmap_handle_t *out_handle) {
    if (offset > asset_data.size() || size > asset_data.size() - offset) return -1;
    *out_ptr = asset_data.data() + offset;
    *out_handle = 1;
    return ESP_OK;
}

// Original chair art is placed at 60% size in the source scene. The sprite
// blob contains the unscaled art, so apply that placement scale here.
static void draw_chair(std::vector<uint16_t> &pixels, const SpriteFrame &f) {
    const uint8_t *src = asset_data.data() + f.offset;
    const uint8_t *alpha = src + f.w * f.h * 2;
    const int x0 = static_cast<int>(f.sx * .8f) + 30;
    const int y0 = 40 + static_cast<int>(f.sy * .8f);
    const float factor = 1.2f; // 0.6 chair scale * 2 from 240px sprite to 480px scene
    const int width = static_cast<int>(f.w * factor + .5f);
    const int height = static_cast<int>(f.h * factor + .5f);
    for (int y = 0; y < height; ++y) {
        int yy = y0 + y; if (yy < 0 || yy >= 480) continue;
        int sy = std::min<int>(f.h - 1, static_cast<int>(y / factor));
        for (int x = 0; x < width; ++x) {
            int xx = x0 + x; if (xx < 0 || xx >= 480) continue;
            int sx = std::min<int>(f.w - 1, static_cast<int>(x / factor));
            int i = sy * f.w + sx; unsigned a = alpha[i]; if (!a) continue;
            uint16_t v = src[i*2] | (uint16_t(src[i*2+1]) << 8), &d = pixels[yy*480+xx];
            if (a == 255) { d = v; continue; }
            int r = (((v>>11)&31)*a + ((d>>11)&31)*(255-a)) / 255;
            int g = (((v>>5)&63)*a + ((d>>5)&63)*(255-a)) / 255;
            int b = ((v&31)*a + (d&31)*(255-a)) / 255;
            d = (r<<11)|(g<<5)|b;
        }
    }
}

static void scene_background(Canvas2D &c, std::vector<uint16_t> &pixels, int character, bool idle) {
    c.beginFrame();
    c.clear(C2DColor::hex("#f2f2f0"));
    const SpriteSeq *chair = sprite_seq(character, character == 0 ? SEQ_CHAIR_PINK : SEQ_CHAIR_GRAY);
    if (chair && chair->count) draw_chair(pixels, chair->frames[chair->count > 1 ? 1 : 0]);
}

static FastHeadBounds draw_scene(Canvas2D &c, std::vector<uint16_t> &pixels, PetLogic &logic) {
    const int character = logic.character == YIER ? 0 : 1;
    scene_background(c, pixels, character, false);
    c.save();
    c.translate(0, 40);
    c.scale(0.8f, 0.8f);
    Workstation ws;
    ws.pressDepths = logic.depths;
    ws.mouse = logic.mouse;
    ws.mouseButtons = logic.mouseButtons;
    ws.devicesFacePet = logic.devicesFacePet;
    ws.keyboardLayout = logic.layout;
    const HeadHitArea head = drawBearScene(c, logic.hasLeft ? &logic.leftPose : nullptr,
                  logic.hasRight ? &logic.rightPose : nullptr, ws, logic.character,
                  logic.facing, logic.rub, logic.hasSweat ? &logic.sweat : nullptr,
                  1, nullptr, logic.typingLean);
    // Do not bake the transient projected key on top of the opaque paw.
    c.restore();
    FastHeadBounds bounds{};
    head.transform.transformPoint(120, 88, bounds.center_x, bounds.center_y);
    bounds.radius_x = 78 * hypotf(head.transform.a, head.transform.b);
    bounds.radius_y = 66 * hypotf(head.transform.c, head.transform.d);
    return bounds;
}

static void draw_sequence(Canvas2D &c, std::vector<uint16_t> &pixels, int character,
                          SeqId id, const SpriteFrame &frame) {
    if (id == SEQ_EXIT || id == SEQ_SWITCH) {
        c.beginFrame();
        c.clear(C2DColor::hex("#f2f2f0"));
        sprite_blit(pixels.data(), frame, 1.0f, 480);
        return;
    }
    scene_background(c, pixels, character, true);
    sprite_blit(pixels.data(), frame, 1.0f, 480);
    if (id != SEQ_FISHING) {
        c.save();
        c.translate(0, 40);
        c.scale(0.8f, 0.8f);
        Workstation ws;
        ws.mouse = mouseHomeFor();
        drawWorkstation(c, ws, character ? BUBU : YIER);
        c.restore();
    }
}

int main(int argc, char **argv) {
    if (argc != 3) { std::fprintf(stderr, "usage: build_fast_frames assets.bin fast_frames.bin\n"); return 2; }
    FILE *input = std::fopen(argv[1], "rb");
    if (!input) return 3;
    std::fseek(input, 0, SEEK_END);
    long len = std::ftell(input);
    if (len <= 0) return 4;
    std::rewind(input);
    asset_data.resize(static_cast<size_t>(len));
    if (std::fread(asset_data.data(), 1, asset_data.size(), input) != asset_data.size()) return 5;
    std::fclose(input);
    if (!sprites_mount()) return 6;
    FILE *output = std::fopen(argv[2], "wb");
    if (!output) return 7;
    auto header = std::make_unique<FastFramesHeader>();
    std::memcpy(header->magic, "YIERFRM3", 8);
    header->width = FAST_FRAME_WIDTH;
    header->height = FAST_FRAME_HEIGHT;
    header->characters = 2;
    header->frames_per_character = FAST_FRAMES_PER_CHARACTER;
    header->frame_bytes = FAST_FRAME_BYTES;
    if (std::fwrite(header.get(), 1, sizeof(*header), output) != sizeof(*header)) return 8;
    std::vector<uint16_t> pixels(FAST_FRAME_WIDTH * FAST_FRAME_HEIGHT);
    std::vector<uint8_t> packed(compressBound(FAST_FRAME_BYTES));
    Canvas2D canvas(pixels.data(), FAST_FRAME_WIDTH, FAST_FRAME_HEIGHT);
    uint32_t written = 0;
    auto write_frame = [&](int character, uint32_t frame, FastHeadBounds head) {
        uLongf packed_size = packed.size();
        if (compress2(packed.data(), &packed_size, reinterpret_cast<const Bytef *>(pixels.data()),
                      FAST_FRAME_BYTES, 9) != Z_OK) return false;
        long offset = std::ftell(output);
        if (offset < 0 || static_cast<uint64_t>(offset) + packed_size > 0xbf0000) return false;
        FastFrameIndex &entry = header->frames[character * FAST_FRAMES_PER_CHARACTER + frame];
        entry.offset = static_cast<uint32_t>(offset);
        entry.size = static_cast<uint32_t>(packed_size);
        entry.head = head;
        ++written;
        return std::fwrite(packed.data(), 1, packed_size, output) == packed_size;
    };
    for (int character = 0; character < 2; ++character) {
        for (uint32_t frame = 0; frame < FAST_SEQUENCE_BASE; ++frame) {
            PetLogic logic;
            logic.init(0);
            logic.entranceActive = false;
            logic.character = character ? BUBU : YIER;
            logic.selectedCharacter = logic.character;
            uint32_t now = 100;
            if (frame >= FAST_KEY_BASE && frame < FAST_MOUSE_BASE) {
                const char *key = FAST_KEY_CODES[frame - FAST_KEY_BASE];
                if (!keyForCode(key)) { std::fprintf(stderr, "unknown key: %s\n", key); return 9; }
                logic.keyDown(key, now);
            } else if (frame >= FAST_MOUSE_BASE && frame < FAST_RUB_BASE) {
                int cell = frame - FAST_MOUSE_BASE;
                int dx = ((cell % 3) - 1) * 60;
                int dy = ((cell / 3) - 1) * 70;
                logic.mouseMove(dx, dy, now);
            } else if (frame >= FAST_RUB_BASE) {
                const int dx[] = {-36, 36, 0};
                const int dy[] = {-10, -10, 32};
                logic.headRub(dx[frame - FAST_RUB_BASE], dy[frame - FAST_RUB_BASE], true, now);
            }
            for (int i = 0; i < 15; ++i) { now += 16; logic.tick(now); }
            const FastHeadBounds head = draw_scene(canvas, pixels, logic);
            if (!write_frame(character, frame, head)) return 10;
        }
        for (uint32_t id = 0; id < FAST_SEQUENCE_COUNT; ++id) {
            const SpriteSeq *seq = sprite_seq(character, static_cast<SeqId>(id));
            if (!seq) continue;
            if (seq->count > FAST_SEQUENCE_SLOTS) return 11;
            for (uint32_t n = 0; n < seq->count; ++n) {
                draw_sequence(canvas, pixels, character, static_cast<SeqId>(id), seq->frames[n]);
                if (!write_frame(character, FAST_SEQUENCE_BASE + id * FAST_SEQUENCE_SLOTS + n, {})) return 12;
            }
        }
        std::printf("generated character %d\n", character + 1);
        std::fflush(stdout);
    }
    const long total = std::ftell(output);
    if (total < 0) return 13;
    header->total_bytes = static_cast<uint32_t>(total);
    std::rewind(output);
    if (std::fwrite(header.get(), 1, sizeof(*header), output) != sizeof(*header)) return 14;
    if (std::fclose(output) != 0) return 15;
    std::printf("wrote %u compressed frames in %u bytes\n", written, header->total_bytes);
    return 0;
}
