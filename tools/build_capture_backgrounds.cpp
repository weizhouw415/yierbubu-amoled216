#define main fast_frame_generator_main
#include "build_fast_frames.cpp"
#undef main
int main(int argc, char **argv) {
    if (argc != 3) return 2;
    FILE *input = std::fopen(argv[1], "rb");
    if (!input) return 3;
    std::fseek(input, 0, SEEK_END); long n = std::ftell(input); std::rewind(input);
    if (n <= 0) return 4;
    asset_data.resize(n);
    if (std::fread(asset_data.data(), 1, n, input) != static_cast<size_t>(n)) return 5;
    std::fclose(input);
    if (!sprites_mount()) return 6;
    std::vector<uint16_t> pixels(FAST_FRAME_WIDTH * FAST_FRAME_HEIGHT);
    Canvas2D canvas(pixels.data(), FAST_FRAME_WIDTH, FAST_FRAME_HEIGHT);
    for (int ch = 0; ch < 2; ++ch) {
        scene_background(canvas, pixels, ch, true);
        for (int layer = 0; layer < 2; ++layer) {
            if (layer) {
                canvas.save(); canvas.translate(0, 40); canvas.scale(.8f, .8f);
                Workstation ws; ws.mouse = mouseHomeFor();
                drawWorkstation(canvas, ws, ch ? BUBU : YIER); canvas.restore();
            }
            char path[1024]; std::snprintf(path, sizeof(path), "%s/%s%d.raw", argv[2], layer ? "desk" : "chair", ch);
            FILE *out = std::fopen(path, "wb");
            if (!out || std::fwrite(pixels.data(), sizeof(uint16_t), pixels.size(), out) != pixels.size()) return 7;
            if (std::fclose(out)) return 8;
        }
    }
    return 0;
}
