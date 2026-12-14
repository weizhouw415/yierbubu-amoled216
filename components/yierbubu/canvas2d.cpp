#include "canvas2d.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <algorithm>
#include <esp_heap_caps.h>

static inline uint16_t pack565(int r, int g, int b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
static inline void unpack565(uint16_t v, int &r, int &g, int &b) {
    r = (v >> 8) & 0xF8; r |= r >> 5;
    g = (v >> 3) & 0xFC; g |= g >> 6;
    b = (v << 3) & 0xF8; b |= b >> 5;
}

C2DColor C2DColor::hex(const char *s) {
    C2DColor c;
    if (s[0] == '#') s++;
    int n = (int)strlen(s);
    auto hx = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return 0;
    };
    if (n == 3) {
        c.r = hx(s[0]) * 17; c.g = hx(s[1]) * 17; c.b = hx(s[2]) * 17;
    } else if (n >= 6) {
        c.r = hx(s[0]) * 16 + hx(s[1]);
        c.g = hx(s[2]) * 16 + hx(s[3]);
        c.b = hx(s[4]) * 16 + hx(s[5]);
    }
    return c;
}

C2DMat C2DMat::multiply(const C2DMat &o) const {
    C2DMat r;
    r.a = a * o.a + c * o.b;
    r.b = b * o.a + d * o.b;
    r.c = a * o.c + c * o.d;
    r.d = b * o.c + d * o.d;
    r.e = a * o.e + c * o.f + e;
    r.f = b * o.e + d * o.f + f;
    return r;
}
C2DMat C2DMat::translated(float x, float y) const {
    C2DMat t; t.e = x; t.f = y;
    return multiply(t);
}
C2DMat C2DMat::scaled(float x, float y) const {
    C2DMat t; t.a = x; t.d = y;
    return multiply(t);
}
C2DMat C2DMat::rotated(float rad) const {
    C2DMat t;
    t.a = cosf(rad); t.b = sinf(rad); t.c = -sinf(rad); t.d = cosf(rad);
    return multiply(t);
}
void C2DMat::transformPoint(float x, float y, float &ox, float &oy) const {
    ox = a * x + c * y + e;
    oy = b * x + d * y + f;
}
C2DMat C2DMat::inverse() const {
    C2DMat r;
    float det = a * d - b * c;
    if (fabsf(det) < 1e-9) return r;
    float id = 1.0f / det;
    r.a = d * id; r.b = -b * id; r.c = -c * id; r.d = a * id;
    r.e = (c * f - d * e) * id;
    r.f = (b * e - a * f) * id;
    return r;
}

float c2d_mix(float a, float b, float t) { return a + (b - a) * t; }
float c2d_clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
float c2d_smoothStep(float t) {
    t = c2d_clamp(t, 0, 1);
    return t * t * (3 - 2 * t);
}

Canvas2D::Canvas2D(uint16_t *buf, int w, int h) : buf_(buf), w_(w), h_(h) {}
Canvas2D::~Canvas2D() { free(clip_pool_); }

void Canvas2D::save() { stack_.push_back(st_); }
void Canvas2D::restore() {
    if (!stack_.empty()) {
        st_ = stack_.back();
        stack_.pop_back();
        bindClip(st_.clip_id);
    }
}
void Canvas2D::bindClip(int id) {
    cw_ = (w_ + 1) / 2;
    ch_ = (h_ + 1) / 2;
    clip_cur_ = (id > 0 && id <= clip_count_ && clip_pool_)
                    ? clip_pool_ + (size_t)(id - 1) * cw_ * ch_ : nullptr;
}
void Canvas2D::beginFrame() {
    stack_.clear();
    st_ = State{};
    clip_count_ = 0;
    clip_cur_ = nullptr;
    subs_.clear();
    cur_.clear();
    has_cur_ = false;
}
void Canvas2D::translate(float x, float y) { st_.m = st_.m.translated(x, y); }
void Canvas2D::scale(float x, float y) { st_.m = st_.m.scaled(x, y); }
void Canvas2D::rotate(float rad) { st_.m = st_.m.rotated(rad); }
void Canvas2D::transform(float a, float b, float c, float d, float e, float f) {
    C2DMat t{a, b, c, d, e, f};
    st_.m = st_.m.multiply(t);
}
void Canvas2D::setTransform(const C2DMat &m) { st_.m = m; }

void Canvas2D::beginPath() {
    subs_.clear();
    cur_.clear();
    has_cur_ = false;
}
void Canvas2D::pushPoint(float x, float y) {
    float dx, dy;
    st_.m.transformPoint(x, y, dx, dy);
    cur_.push_back(dx);
    cur_.push_back(dy);
    cx_ = x; cy_ = y;
    has_cur_ = true;
}
void Canvas2D::moveTo(float x, float y) {
    endSub(false);
    sx_ = x; sy_ = y;
    pushPoint(x, y);
}
void Canvas2D::lineTo(float x, float y) {
    if (!has_cur_) moveTo(x, y);
    else pushPoint(x, y);
}
void Canvas2D::flattenBezier(float x0, float y0, float c1x, float c1y, float c2x, float c2y,
                             float x1, float y1, int depth) {
    // flatness in device space
    float ax, ay, bx, by, cx2, cy2, dx2, dy2;
    st_.m.transformPoint(x0, y0, ax, ay);
    st_.m.transformPoint(c1x, c1y, bx, by);
    st_.m.transformPoint(c2x, c2y, cx2, cy2);
    st_.m.transformPoint(x1, y1, dx2, dy2);
    float d1 = fabsf(bx - (ax + dx2) * 0.5f) + fabsf(by - (ay + dy2) * 0.5f);
    float d2 = fabsf(cx2 - (ax + dx2) * 0.5f) + fabsf(cy2 - (ay + dy2) * 0.5f);
    if (depth > 10 || (d1 + d2) < 0.6f) {
        cur_.push_back(dx2);
        cur_.push_back(dy2);
        cx_ = x1; cy_ = y1;
        has_cur_ = true;
        return;
    }
    float m01x = (x0 + c1x) / 2, m01y = (y0 + c1y) / 2;
    float m12x = (c1x + c2x) / 2, m12y = (c1y + c2y) / 2;
    float m23x = (c2x + x1) / 2, m23y = (c2y + y1) / 2;
    float m012x = (m01x + m12x) / 2, m012y = (m01y + m12y) / 2;
    float m123x = (m12x + m23x) / 2, m123y = (m12y + m23y) / 2;
    float mx = (m012x + m123x) / 2, my = (m012y + m123y) / 2;
    flattenBezier(x0, y0, m01x, m01y, m012x, m012y, mx, my, depth + 1);
    flattenBezier(mx, my, m123x, m123y, m23x, m23y, x1, y1, depth + 1);
}
void Canvas2D::bezierCurveTo(float c1x, float c1y, float c2x, float c2y, float x, float y) {
    if (!has_cur_) moveTo(c1x, c1y);
    flattenBezier(cx_, cy_, c1x, c1y, c2x, c2y, x, y, 0);
}
void Canvas2D::quadraticCurveTo(float cx, float cy, float x, float y) {
    if (!has_cur_) moveTo(cx, cy);
    float c1x = cx_ + 2.0f / 3.0f * (cx - cx_);
    float c1y = cy_ + 2.0f / 3.0f * (cy - cy_);
    float c2x = x + 2.0f / 3.0f * (cx - x);
    float c2y = y + 2.0f / 3.0f * (cy - y);
    flattenBezier(cx_, cy_, c1x, c1y, c2x, c2y, x, y, 0);
}
void Canvas2D::closePath() {
    if (has_cur_ && !cur_.empty()) {
        cur_.push_back(cur_[0]);
        cur_.push_back(cur_[1]);
        endSub(true);
        cx_ = sx_; cy_ = sy_;
    }
}
void Canvas2D::endSub(bool closed) {
    if (cur_.size() >= 4) {
        Sub s;
        s.pts.swap(cur_);
        s.closed = closed;
        subs_.push_back(std::move(s));
    }
    cur_.clear();
}
void Canvas2D::rect(float x, float y, float w, float h) {
    moveTo(x, y);
    lineTo(x + w, y);
    lineTo(x + w, y + h);
    lineTo(x, y + h);
    closePath();
}
void Canvas2D::ellipse(float cx, float cy, float rx, float ry, float rot, float a0, float a1) {
    const int N = 28;
    float cr = cosf(rot), sr = sinf(rot);
    for (int i = 0; i <= N; i++) {
        float t = a0 + (a1 - a0) * i / N;
        float px = cosf(t) * rx, py = sinf(t) * ry;
        float x = cx + px * cr - py * sr;
        float y = cy + px * sr + py * cr;
        if (i == 0) moveTo(x, y);
        else lineTo(x, y);
    }
    if (fabsf(a1 - a0) >= 6.28f) closePath();
}
void Canvas2D::addPathPoly(const float *pts, int n) {
    for (int i = 0; i < n; i++) {
        if (i == 0) moveTo(pts[0], pts[1]);
        else lineTo(pts[2 * i], pts[2 * i + 1]);
    }
    closePath();
}

void Canvas2D::blendPx(int x, int y, const C2DColor &c, float cov) {
    if (x < 0 || y < 0 || x >= w_ || y >= h_) return;
    float a = cov * c.a * st_.alpha;
    if (a <= 0.003f) return;
    if (clip_cur_ && clip_cur_[(y >> 1) * cw_ + (x >> 1)] == 0) return;
    uint16_t &p = buf_[y * w_ + x];
    if (a >= 0.996f) {
        p = pack565(c.r, c.g, c.b);
        return;
    }
    int dr, dg, db;
    unpack565(p, dr, dg, db);
    int r = (int)(c.r * a + dr * (1 - a));
    int g = (int)(c.g * a + dg * (1 - a));
    int b = (int)(c.b * a + db * (1 - a));
    p = pack565(r, g, b);
}
void Canvas2D::fillSpan(int y, int x0, int x1, const C2DColor &c) {
    if (y < 0 || y >= h_) return;
    x0 = std::max(x0, 0);
    x1 = std::min(x1, w_);
    for (int x = x0; x < x1; x++) blendPx(x, y, c, 1.0f);
}

void Canvas2D::fillSubs(const std::vector<Sub> &subs, const C2DColor &c, bool evenodd) {
    // scanline crossings
    int y0 = h_, y1 = 0;
    for (auto &s : subs)
        for (size_t i = 1; i < s.pts.size(); i += 2) {
            int yy = (int)s.pts[i];
            y0 = std::min(y0, yy);
            y1 = std::max(y1, yy);
        }
    y0 = std::max(y0, 0);
    y1 = std::min(y1, h_ - 1);
    std::vector<std::pair<float, int>> xs;
    for (int y = y0; y <= y1; y++) {
        float yc = y + 0.5f;
        xs.clear();
        for (auto &s : subs) {
            size_t n = s.pts.size() / 2;
            for (size_t i = 0; i < n; i++) {
                size_t j = (i + 1) % n;
                if (!s.closed && j == 0) break;
                float ya = s.pts[2 * i + 1], yb = s.pts[2 * j + 1];
                if ((ya <= yc && yb > yc) || (yb <= yc && ya > yc)) {
                    float t = (yc - ya) / (yb - ya);
                    float x = s.pts[2 * i] + t * (s.pts[2 * j] - s.pts[2 * i]);
                    xs.emplace_back(x, yb > ya ? 1 : -1);
                }
            }
        }
        if (xs.empty()) continue;
        std::sort(xs.begin(), xs.end());
        int wind = 0;
        float span_start = 0;
        bool in = false;
        for (auto &e : xs) {
            bool was_in = in;
            if (evenodd) in = !in;
            else {
                wind += e.second;
                in = wind != 0;
            }
            if (in && !was_in) span_start = e.first;
            else if (!in && was_in)
                fillSpan(y, (int)floorf(span_start + 0.5f), (int)floorf(e.first + 0.5f), c);
        }
    }
}

void Canvas2D::fill(const C2DColor &c, bool evenodd) {
    endSub(false);
    fillSubs(subs_, c, evenodd);
}

void Canvas2D::disc(float cx, float cy, float r, const C2DColor &c) {
    Sub s;
    const int N = 12;
    for (int i = 0; i < N; i++) {
        float t = 6.2831853f * i / N;
        s.pts.push_back(cx + cosf(t) * r);
        s.pts.push_back(cy + sinf(t) * r);
    }
    s.closed = true;
    std::vector<Sub> one{s};
    fillSubs(one, c, false);
}

void Canvas2D::strokePoly(const std::vector<float> &pts, bool closed, const C2DColor &c, float width) {
    float r = width * 0.5f;
    size_t n = pts.size() / 2;
    if (n < 2) return;
    size_t segs = closed ? n : n - 1;
    std::vector<Sub> quads;
    for (size_t i = 0; i < segs; i++) {
        size_t j = (i + 1) % n;
        float x0 = pts[2 * i], y0 = pts[2 * i + 1];
        float x1 = pts[2 * j], y1 = pts[2 * j + 1];
        float dx = x1 - x0, dy = y1 - y0;
        float len = hypotf(dx, dy);
        if (len < 1e-6f) continue;
        float px = -dy / len * r, py = dx / len * r;
        Sub q;
        q.pts = {x0 + px, y0 + py, x1 + px, y1 + py, x1 - px, y1 - py, x0 - px, y0 - py};
        q.closed = true;
        quads.push_back(std::move(q));
    }
    fillSubs(quads, c, false);
    for (size_t i = 0; i < n; i++) disc(pts[2 * i], pts[2 * i + 1], r, c);
}

void Canvas2D::stroke(const C2DColor &c, float width) {
    endSub(false);
    // stroke width is in user coords: scale by transform magnitude
    float sx = hypotf(st_.m.a, st_.m.b);
    float sy = hypotf(st_.m.c, st_.m.d);
    float w = width * (sx + sy) * 0.5f;
    for (auto &s : subs_) strokePoly(s.pts, s.closed, c, w);
}

void Canvas2D::clip(bool evenodd) {
    endSub(false);
    cw_ = (w_ + 1) / 2;
    ch_ = (h_ + 1) / 2;
    if (!clip_pool_)
        clip_pool_ = (uint8_t *)heap_caps_malloc((size_t)CLIP_MAX * cw_ * ch_, MALLOC_CAP_SPIRAM);
    if (!clip_pool_ || clip_count_ >= CLIP_MAX) return;
    uint8_t *mask = clip_pool_ + (size_t)clip_count_ * cw_ * ch_;
    memset(mask, 0, (size_t)cw_ * ch_);
    // half-res coverage mask (PSRAM-friendly); scanline fill writing 255
    int y0 = ch_, y1 = 0;
    for (auto &s : subs_)
        for (size_t i = 1; i < s.pts.size(); i += 2) {
            y0 = std::min(y0, (int)s.pts[i] / 2);
            y1 = std::max(y1, (int)s.pts[i] / 2);
        }
    y0 = std::max(y0, 0);
    y1 = std::min(y1, ch_ - 1);
    std::vector<std::pair<float, int>> xs;
    for (int y = y0; y <= y1; y++) {
        float yc = y * 2 + 1.0f;
        xs.clear();
        for (auto &s : subs_) {
            size_t n = s.pts.size() / 2;
            for (size_t i = 0; i < n; i++) {
                size_t j = (i + 1) % n;
                if (!s.closed && j == 0) break;
                float ya = s.pts[2 * i + 1], yb = s.pts[2 * j + 1];
                if ((ya <= yc && yb > yc) || (yb <= yc && ya > yc)) {
                    float t = (yc - ya) / (yb - ya);
                    xs.emplace_back(s.pts[2 * i] + t * (s.pts[2 * j] - s.pts[2 * i]), yb > ya ? 1 : -1);
                }
            }
        }
        std::sort(xs.begin(), xs.end());
        int wind = 0;
        float start = 0;
        bool in = false;
        for (auto &e : xs) {
            bool was = in;
            if (evenodd) in = !in;
            else { wind += e.second; in = wind != 0; }
            if (in && !was) start = e.first;
            else if (!in && was) {
                int a = std::max(0, (int)floorf(start * 0.5f + 0.5f));
                int b = std::min(cw_, (int)floorf(e.first * 0.5f + 0.5f));
                if (b > a) memset(&mask[y * cw_ + a], 255, b - a);
            }
        }
    }
    if (clip_cur_)
        for (size_t i = 0; i < (size_t)cw_ * ch_; i++) mask[i] = (uint8_t)((mask[i] * clip_cur_[i]) >> 8);
    clip_count_++;
    st_.clip_id = clip_count_;
    clip_cur_ = mask;
}
void Canvas2D::clipRect(float x, float y, float w, float h) {
    beginPath();
    rect(x, y, w, h);
    clip();
}
void Canvas2D::clearClip() {
    st_.clip_id = 0;
    clip_cur_ = nullptr;
}
void Canvas2D::clear(const C2DColor &c) {
    uint16_t v = pack565(c.r, c.g, c.b);
    for (int i = 0; i < w_ * h_; i++) buf_[i] = v;
}

void Canvas2D::lightCone(float width, float height, float bottomWidth, const C2DColor &c) {
    // trapezoid (-bw/2,0)..(-w/2,-h)..(w/2,-h)..(bw/2,0), vertical gradient
    float pts[8] = {-bottomWidth / 2, 0, -width / 2, -height, width / 2, -height, bottomWidth / 2, 0};
    Sub s;
    for (int i = 0; i < 4; i++) {
        float dx, dy;
        st_.m.transformPoint(pts[2 * i], pts[2 * i + 1], dx, dy);
        s.pts.push_back(dx);
        s.pts.push_back(dy);
    }
    s.closed = true;
    float ytop = s.pts[3], ybot = s.pts[1];
    if (ytop > ybot) std::swap(ytop, ybot);
    int ya = std::max(0, (int)ytop), yb = std::min(h_ - 1, (int)ybot);
    std::vector<std::pair<float, int>> xs;
    for (int y = ya; y <= yb; y++) {
        float yc = y + 0.5f;
        xs.clear();
        for (int i = 0; i < 4; i++) {
            int j = (i + 1) % 4;
            float y0 = s.pts[2 * i + 1], y1 = s.pts[2 * j + 1];
            if ((y0 <= yc && y1 > yc) || (y1 <= yc && y0 > yc)) {
                float t = (yc - y0) / (y1 - y0);
                xs.emplace_back(s.pts[2 * i] + t * (s.pts[2 * j] - s.pts[2 * i]), 0);
            }
        }
        std::sort(xs.begin(), xs.end());
        if (xs.size() < 2) continue;
        float t = (ybot - yc) / (ybot - ytop);   // 0 at bottom, 1 at top
        float a = t < 0.42f ? 1.0f : 1.0f - (t - 0.42f) / 0.58f;
        C2DColor cc = c;
        cc.a = c.a * a;
        fillSpan(y, (int)floorf(xs[0].first + 0.5f), (int)floorf(xs[1].first + 0.5f), cc);
    }
}
