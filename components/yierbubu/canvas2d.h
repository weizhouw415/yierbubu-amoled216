#pragma once
// Minimal Canvas2D-compatible vector renderer for RGB565 buffers.
// Subset of the API used by the YIERBUBU original TypeScript renderer:
// path building (move/line/bezier/quadratic/close/rect/ellipse), affine
// transform stack, nonzero/evenodd scanline fill, round-cap/join stroke,
// path & rect clipping, globalAlpha, linear-gradient cone fill.
#include <stdint.h>
#include <vector>
#include <string>

struct C2DColor {
    uint8_t r = 0, g = 0, b = 0;
    float a = 1.0f;
    static C2DColor hex(const char *s);          // "#rrggbb" or "#rgb"
};

struct C2DMat {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    C2DMat multiply(const C2DMat &o) const;
    C2DMat translated(float x, float y) const;
    C2DMat scaled(float x, float y) const;
    C2DMat rotated(float rad) const;
    void transformPoint(float x, float y, float &ox, float &oy) const;
    C2DMat inverse() const;
};

class Canvas2D {
public:
    Canvas2D(uint16_t *buf, int w, int h);
    ~Canvas2D();
    Canvas2D(const Canvas2D &) = delete;
    Canvas2D &operator=(const Canvas2D &) = delete;
    int width() const { return w_; }
    int height() const { return h_; }

    // state stack
    void save();
    void restore();
    void translate(float x, float y);
    void scale(float x, float y);
    void rotate(float rad);
    void transform(float a, float b, float c, float d, float e, float f);
    void setTransform(const C2DMat &m);
    C2DMat getTransform() const { return st_.m; }
    void setGlobalAlpha(float a) { st_.alpha = a; }
    float globalAlpha() const { return st_.alpha; }

    // path
    void beginPath();
    void moveTo(float x, float y);
    void lineTo(float x, float y);
    void bezierCurveTo(float c1x, float c1y, float c2x, float c2y, float x, float y);
    void quadraticCurveTo(float cx, float cy, float x, float y);
    void closePath();
    void rect(float x, float y, float w, float h);
    void ellipse(float cx, float cy, float rx, float ry, float rot, float a0, float a1);
    void addPathPoly(const float *pts, int n);   // pre-flattened polygon helper

    // paint
    void fill(const C2DColor &c, bool evenodd = false);
    void stroke(const C2DColor &c, float width);
    void clip(bool evenodd = false);             // intersect current path into clip mask
    void clipRect(float x, float y, float w, float h);
    void clear(const C2DColor &c);
    // vertical linear gradient trapezoid (key-projection light cone), local coords
    void lightCone(float width, float height, float bottomWidth, const C2DColor &c);

    void clearClip();
    void beginFrame();          // resets clip mask pool + state stack

private:
    struct State {
        C2DMat m;
        float alpha = 1;
        int clip_id = 0;
    };
    struct Sub {
        std::vector<float> pts;                  // flattened, device coords
        bool closed = false;
    };
    uint16_t *buf_;
    int w_, h_;
    State st_;
    std::vector<State> stack_;
    std::vector<Sub> subs_;
    std::vector<float> cur_;
    bool has_cur_ = false;
    float cx_ = 0, cy_ = 0;                      // current point (user coords)
    float sx_ = 0, sy_ = 0;                      // subpath start
    uint8_t *clip_cur_ = nullptr;                // half-res coverage, null = no clip
    int cw_ = 0, ch_ = 0;
    int clip_count_ = 0;
    uint8_t *clip_pool_ = nullptr;               // PSRAM pool of masks
    static const int CLIP_MAX = 24;
    void bindClip(int id);

    void flattenBezier(float x0, float y0, float c1x, float c1y, float c2x, float c2y,
                       float x1, float y1, int depth);
    void pushPoint(float x, float y);
    void endSub(bool closed);
    void fillSubs(const std::vector<Sub> &subs, const C2DColor &c, bool evenodd);
    void blendPx(int x, int y, const C2DColor &c, float cov);
    void fillSpan(int y, int x0, int x1, const C2DColor &c);
    void strokePoly(const std::vector<float> &pts, bool closed, const C2DColor &c, float width);
    void disc(float cx, float cy, float r, const C2DColor &c);
};

// helpers ported from drawUtils.ts
float c2d_mix(float a, float b, float t);
float c2d_clamp(float v, float lo, float hi);
float c2d_smoothStep(float t);
