#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "esp_heap_caps.h"
#include "canvas2d.h"
#include "orig_bear.h"
#include "orig_devices.h"
#include "pet_logic.h"

static uint64_t scene_hash(const std::vector<uint16_t> &pixels) {
    uint64_t hash = 1469598103934665603ULL;
    for (uint16_t pixel : pixels) { hash ^= pixel; hash *= 1099511628211ULL; }
    return hash;
}

static void draw(Canvas2D &canvas, PetLogic &logic, uint32_t now, bool half = false) {
    canvas.beginFrame();
    canvas.clear(C2DColor::hex("#f2f2f0"));
    canvas.save();
    canvas.translate(0, half ? 20 : 40);
    canvas.scale(half ? 0.4f : 0.8f, half ? 0.4f : 0.8f);
    Workstation ws;
    ws.pressDepths = logic.depths;
    ws.mouse = logic.mouse;
    ws.mouseButtons = logic.mouseButtons;
    ws.devicesFacePet = logic.devicesFacePet;
    ws.keyboardLayout = logic.layout;
    drawBearScene(canvas, logic.hasLeft ? &logic.leftPose : nullptr,
                  logic.hasRight ? &logic.rightPose : nullptr, ws, logic.character,
                  logic.facing, logic.rub, logic.hasSweat ? &logic.sweat : nullptr,
                  1, nullptr, logic.typingLean);
    drawCanvasKeyProjections(canvas, logic.projections, static_cast<float>(now));
    drawMouseClickEffects(canvas, logic.clickEffects, logic.character == YIER, static_cast<float>(now));
    canvas.restore();
}

int main() {
    std::vector<uint16_t> pixels(480 * 480);
    PetLogic logic;
    logic.init(0);
    logic.entranceActive = false;
    Canvas2D canvas(pixels.data(), 480, 480);
    draw(canvas, logic, 100);
    const uint64_t initial = scene_hash(pixels);
    const size_t allocations = host_clip_allocations;
    assert(allocations == 1);
    logic.keyDown("KeyF", 101);
    for (uint32_t t = 116; t < 516; t += 16) logic.tick(t);
    draw(canvas, logic, 516);
    assert(scene_hash(pixels) != initial);
    if (const char *path = std::getenv("YIER_PREVIEW_PPM")) {
        FILE *preview = std::fopen(path, "wb");
        assert(preview);
        std::fprintf(preview, "P6\n480 480\n255\n");
        for (uint16_t v : pixels) {
            unsigned char rgb[] = {static_cast<unsigned char>((v >> 8) & 0xf8),
                                   static_cast<unsigned char>((v >> 3) & 0xfc),
                                   static_cast<unsigned char>((v << 3) & 0xf8)};
            rgb[0] |= rgb[0] >> 5; rgb[1] |= rgb[1] >> 6; rgb[2] |= rgb[2] >> 5;
            std::fwrite(rgb, 1, sizeof(rgb), preview);
        }
        std::fclose(preview);
    }
    logic.keyUp("KeyF", 516);
    for (uint32_t i = 0; i < 120; ++i) {
        logic.tick(532 + i * 100);
        draw(canvas, logic, 532 + i * 100);
    }
    assert(host_clip_allocations == allocations);
    logic.selectCharacter(BUBU, 13000);
    for (uint32_t t = 13000; t < 18000; t += 100) logic.tick(t);
    draw(canvas, logic, 18000);
    assert(logic.character == BUBU);
    assert(scene_hash(pixels) != initial);
    std::vector<uint16_t> small_pixels(240 * 240);
    Canvas2D small_canvas(small_pixels.data(), 240, 240);
    draw(small_canvas, logic, 18000, true);
    const uint64_t small_initial = scene_hash(small_pixels);
    logic.keyDown("KeyF", 18001);
    for (uint32_t t = 18016; t < 18516; t += 16) logic.tick(t);
    draw(small_canvas, logic, 18516, true);
    assert(scene_hash(small_pixels) != small_initial);
    PetLogic idle;
    idle.init(1000);
    bool saw_idle = false;
    for (uint32_t t = 1100; t < 35000; t += 100) {
        idle.tick(t);
        saw_idle = saw_idle || idle.activeIdle != IK_NONE;
    }
    assert(saw_idle); // first short idle should start even with no input at all
    std::puts("render smoke test passed: input changes the scene, character changes, clip memory is reused");
}
