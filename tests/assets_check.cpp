#include <cassert>
#include <cstdio>
#include <sys/stat.h>
#include "pet_sprites.h"
#define SPRITES_MANIFEST_IMPL
#include "sprites_manifest.h"

int main(int argc, char **argv) {
    assert(argc == 2);
    struct stat info{};
    assert(stat(argv[1], &info) == 0);
    assert(static_cast<size_t>(info.st_size) == ASSETS_BIN_SIZE);
    for (const auto &frame : SPR_FRAMES) {
        const size_t bytes = static_cast<size_t>(frame.w) * frame.h * (frame.alpha ? 3 : 2);
        assert(frame.w && frame.h && frame.offset + bytes <= static_cast<size_t>(info.st_size));
    }
    for (const auto &character : SPR_SEQS) for (const auto &seq : character) {
        if (!seq.count) continue;
        assert(seq.frames >= SPR_FRAMES && seq.frames + seq.count <= SPR_FRAMES + SPR_FRAME_COUNT);
        assert(seq.enter_idx < seq.count && seq.exit_idx < seq.count);
        assert(seq.cycle_begin < seq.count && seq.cycle_end < seq.count);
    }
    std::puts("sprite asset sizes, offsets and animation frame indices validated");
}
