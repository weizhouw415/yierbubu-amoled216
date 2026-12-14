#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
#include "esp_partition.h"
#include "pet_sprites.h"

// Two rows of RGB565 pixels followed by their separate 8-bit alpha plane.
static const uint8_t asset[] = {
    0x00, 0xf8, 0xe0, 0x07, // red, green
    0x1f, 0x00, 0xff, 0xff, // blue, white
    0xff, 0x00, 0x80, 0xff  // opaque, transparent, half, opaque
};
static esp_partition_t partition{sizeof(asset)};
const esp_partition_t *esp_partition_find_first(int, esp_partition_subtype_t, const char *) { return &partition; }
esp_err_t esp_partition_mmap(const esp_partition_t *, size_t offset, size_t size, int,
                             const void **pointer, esp_partition_mmap_handle_t *handle) {
    if (offset != 0 || size != sizeof(asset)) return -1;
    *pointer = asset;
    *handle = 1;
    return ESP_OK;
}
const KeyPlacement *keyForCode(const char *, KeyboardLayout) { return nullptr; }

int main() {
    assert(sprite_switch_index(0, 4720, 12, false) == 0);
    assert(sprite_switch_index(4719, 4720, 12, false) == 11);
    assert(sprite_switch_index(0, 4720, 12, true) == 11);
    assert(sprite_switch_index(4719, 4720, 12, true) == 0);
    assert(sprite_switch_index(5000, 4720, 12, true) == 0);
    assert(sprites_mount());
    std::vector<uint16_t> pixels(240 * 240, 0);
    SpriteFrame frame{0, 2, 2, 0, 0, 1, 0};
    sprite_blit(pixels.data(), frame, 1.0f, 240);
    assert(pixels[20 * 240] == 0xf800);
    assert(pixels[20 * 240 + 1] == 0);
    assert(pixels[21 * 240] != 0 && pixels[21 * 240] != 0x001f);
    assert(pixels[21 * 240 + 1] == 0xffff);
    std::puts("sprite colour and alpha planes render correctly");
}
