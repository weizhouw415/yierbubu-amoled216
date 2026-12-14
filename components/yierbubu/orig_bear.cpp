// orig_bear.cpp — C++17 port of src/bearScene.ts from the MIT-licensed
// RedIce007/YIERBUBU desktop pet (https://github.com/RedIce007/YIERBUBU).
// Original TypeScript (c) RedIce007, MIT license. See orig_bear.h for the
// scope, dropped features (chair / deskIdle / fishing / nosePick) and the
// gradient / arc approximations. Constants are verbatim from the TS source.
#include "orig_bear.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDeg2Rad = kPi / 180.0f;

using std::max;
using std::min;

float mix(float from, float to, float weight) { return c2d_mix(from, to, weight); }
float clamp(float v, float lo, float hi) { return c2d_clamp(v, lo, hi); }
float smoothStep(float v) { return c2d_smoothStep(v); }

Point mixPoint(Point from, Point to, float weight) {
    return {mix(from.x, to.x, weight), mix(from.y, to.y, weight)};
}
Point offset(Point p, Point dir, float length) {
    return {p.x + dir.x * length, p.y + dir.y * length};
}
Point transformPoint(const C2DMat &m, float x, float y) {
    float ox, oy;
    m.transformPoint(x, y, ox, oy);
    return {ox, oy};
}

// ---------------------------------------------------------------------------
// BearPath: minimal per-frame path recorder standing in for TS `new Path2D()`
// for the DYNAMIC body paths (torso / arms). Commands are affine-transformable
// (addPath with a DOMMatrix equivalent) and replayable into Canvas2D. Static
// TS Path2Ds are plain replay functions instead (see below).
// ---------------------------------------------------------------------------
struct BearPath {
    enum Op : uint8_t { M, L, C, Q, Z };
    struct Cmd { Op op; float v[6]; };
    std::vector<Cmd> cmds;
    bool hasCur = false;
    float cx = 0, cy = 0, sx = 0, sy = 0;

    void moveTo(float x, float y) {
        cmds.push_back({M, {x, y, 0, 0, 0, 0}});
        cx = sx = x; cy = sy = y; hasCur = true;
    }
    void lineTo(float x, float y) {
        if (!hasCur) { moveTo(x, y); return; }
        cmds.push_back({L, {x, y, 0, 0, 0, 0}});
        cx = x; cy = y;
    }
    void bezierCurveTo(float c1x, float c1y, float c2x, float c2y, float x, float y) {
        if (!hasCur) moveTo(c1x, c1y);
        cmds.push_back({C, {c1x, c1y, c2x, c2y, x, y}});
        cx = x; cy = y;
    }
    void quadraticCurveTo(float qx, float qy, float x, float y) {
        if (!hasCur) moveTo(qx, qy);
        cmds.push_back({Q, {qx, qy, x, y, 0, 0}});
        cx = x; cy = y;
    }
    void closePath() {
        if (!hasCur) return;
        cmds.push_back({Z, {0, 0, 0, 0, 0, 0}});
        cx = sx; cy = sy;
    }
    // ctx.arc flatten: canvas connects the current point to the arc start with
    // a line; ccw sweeps negative. ~0.25 rad steps (sagitta < 0.2 device px).
    void arc(float acx, float acy, float r, float a0, float a1, bool ccw) {
        float d = fmodf(a1 - a0, kTwoPi);
        if (ccw) { if (d > 0) d -= kTwoPi; }
        else { if (d < 0) d += kTwoPi; }
        float x0 = acx + r * cosf(a0), y0 = acy + r * sinf(a0);
        if (!hasCur) moveTo(x0, y0);
        else lineTo(x0, y0);
        int n = max(8, (int)ceilf(fabsf(d) / 0.25f));
        for (int i = 1; i <= n; i++) {
            float t = a0 + d * i / n;
            lineTo(acx + r * cosf(t), acy + r * sinf(t));
        }
    }
    // TS path.addPath(other, matrix): affine transform of every control point.
    void addPath(const BearPath &other, const C2DMat &m) {
        for (const Cmd &c : other.cmds) {
            Cmd t = c;
            int pairs = c.op == C ? 3 : c.op == Q ? 2 : c.op == Z ? 0 : 1;
            for (int i = 0; i < pairs; i++) {
                float ox, oy;
                m.transformPoint(c.v[2 * i], c.v[2 * i + 1], ox, oy);
                t.v[2 * i] = ox; t.v[2 * i + 1] = oy;
            }
            cmds.push_back(t);
            if (c.op == M) { sx = t.v[0]; sy = t.v[1]; cx = sx; cy = sy; hasCur = true; }
            else if (c.op == L) { cx = t.v[0]; cy = t.v[1]; }
            else if (c.op == C) { cx = t.v[4]; cy = t.v[5]; }
            else if (c.op == Q) { cx = t.v[2]; cy = t.v[3]; }
            else if (c.op == Z) { cx = sx; cy = sy; }
        }
    }
    void replay(Canvas2D &ctx, const C2DMat *m = nullptr) const {
        auto tp = [&](float x, float y, float &ox, float &oy) {
            if (m) m->transformPoint(x, y, ox, oy);
            else { ox = x; oy = y; }
        };
        for (const Cmd &c : cmds) {
            float a[6];
            int pairs = c.op == C ? 3 : c.op == Q ? 2 : c.op == Z ? 0 : 1;
            for (int i = 0; i < pairs; i++) tp(c.v[2 * i], c.v[2 * i + 1], a[2 * i], a[2 * i + 1]);
            switch (c.op) {
                case M: ctx.moveTo(a[0], a[1]); break;
                case L: ctx.lineTo(a[0], a[1]); break;
                case C: ctx.bezierCurveTo(a[0], a[1], a[2], a[3], a[4], a[5]); break;
                case Q: ctx.quadraticCurveTo(a[0], a[1], a[2], a[3]); break;
                case Z: ctx.closePath(); break;
            }
        }
    }
};

const C2DMat rightPawMirror{-1, 0, 0, 1, 240, 0};

} // namespace

// ---------------------------------------------------------------------------
// Constants (bearScene.ts lines 20-33)
// ---------------------------------------------------------------------------
const C2DColor ink = C2DColor::hex("#48241c");

const BearColors &colorsFor(Character character) {
    static const BearColors yier{C2DColor::hex("#fffefd"), C2DColor::hex("#ffc2bb")};
    static const BearColors bubu{C2DColor::hex("#e4ad92"), C2DColor::hex("#feca8c")};
    return character == Character::BUBU ? bubu : yier;
}

const C2DMat &bearToScene() {
    static const C2DMat m = C2DMat{}
        .translated(keyboardCenterX() - 7, 318)
        .scaled(2, 2)
        .translated(-120, -150);
    return m;
}
const C2DMat &sceneToBear() {
    static const C2DMat m = bearToScene().inverse();
    return m;
}

// ---------------------------------------------------------------------------
// Head paths (bearScene.ts lines 94-153)
// ---------------------------------------------------------------------------
const float sideHeadSegments[9][6] = {
    {57, 142, 0, 0, 0, 0},
    {47, 137, 44, 125, 49, 111},
    {46, 91, 49, 72, 58, 57},
    {70, 36, 92, 26, 117, 26},
    {148, 25, 170, 35, 183, 55},
    {194, 71, 199, 92, 195, 113},
    {192, 129, 184, 140, 169, 145},
    {155, 150, 132, 151, 111, 151},
    {90, 151, 69, 149, 57, 142},
};
const float bubuHeadSegments[9][6] = {
    {78, 149, 0, 0, 0, 0},
    {54, 147, 41, 136, 48, 111},
    {45, 88, 49, 69, 59, 55},
    {71, 35, 94, 25, 117, 25},
    {146, 24, 169, 35, 183, 54},
    {194, 71, 199, 93, 196, 111},
    {202, 135, 191, 146, 166, 149},
    {155.5f, 150.5f, 138.75f, 151.25f, 122, 151.25f},
    {105.25f, 151.25f, 88.5f, 150.5f, 78, 149},
};

HeadPaths makeHeadPaths(const float segments[9][6]) {
    HeadPaths p;
    for (int i = 0; i < 9; i++)
        for (int j = 0; j < 6; j++) p.seg[i][j] = segments[i][j];
    return p;
}
const HeadPaths &sideHead() {
    static const HeadPaths p = makeHeadPaths(sideHeadSegments);
    return p;
}
const HeadPaths &bubuHead() {
    static const HeadPaths p = makeHeadPaths(bubuHeadSegments);
    return p;
}

void pathHeadCheeks(Canvas2D &ctx, const HeadPaths &p) {
    ctx.moveTo(p.seg[0][0], p.seg[0][1]);
    for (int i = 1; i <= 6; i++)
        ctx.bezierCurveTo(p.seg[i][0], p.seg[i][1], p.seg[i][2], p.seg[i][3], p.seg[i][4], p.seg[i][5]);
}
void pathHeadChin(Canvas2D &ctx, const HeadPaths &p) {
    ctx.moveTo(p.seg[6][4], p.seg[6][5]);
    for (int i = 7; i <= 8; i++)
        ctx.bezierCurveTo(p.seg[i][0], p.seg[i][1], p.seg[i][2], p.seg[i][3], p.seg[i][4], p.seg[i][5]);
}
void pathHeadOutline(Canvas2D &ctx, const HeadPaths &p) {
    pathHeadCheeks(ctx, p);
    for (int i = 7; i <= 8; i++)
        ctx.bezierCurveTo(p.seg[i][0], p.seg[i][1], p.seg[i][2], p.seg[i][3], p.seg[i][4], p.seg[i][5]);
    ctx.closePath();
}
void pathHeadWithEars(Canvas2D &ctx, const HeadPaths &p, float leftEarX, float rightEarX) {
    pathHeadOutline(ctx, p);
    ctx.ellipse(leftEarX, 40, 16.5f, 16.5f, -0.32f, 0, kTwoPi);
    ctx.ellipse(rightEarX, 40, 16.5f, 16.5f, nearEarTilt, 0, kTwoPi);
}

HeadPaths puffHeadCheeks(const float base[9][6], float puff) {
    if (puff <= 0.003f) return base == sideHeadSegments ? sideHead() : bubuHead();
    const float lx = puff * 2.5f;
    const float rx = puff * 1.8f;
    const float ly = puff * 0.7f;
    float segs[9][6];
    for (int i = 0; i < 9; i++) {
        const float *s = base[i];
        float *d = segs[i];
        for (int j = 0; j < 6; j++) d[j] = s[j];
        if (i == 0) { d[0] = s[0] - lx * 0.35f; d[1] = s[1] + ly * 0.3f; }
        else if (i == 1) {
            d[0] = s[0] - lx; d[1] = s[1] + ly; d[2] = s[2] - lx * 1.15f;
            d[3] = s[3] + ly * 0.5f; d[4] = s[4] - lx * 0.25f; d[5] = s[5];
        } else if (i == 5) {
            d[2] = s[2] + rx * 0.25f; d[4] = s[4] + rx * 0.45f; d[5] = s[5] + ly * 0.2f;
        } else if (i == 6) {
            d[0] = s[0] + rx * 1.15f; d[1] = s[1] + ly * 0.5f; d[2] = s[2] + rx;
            d[3] = s[3] + ly; d[4] = s[4] + rx * 0.25f; d[5] = s[5] + ly * 0.3f;
        } else if (i == 8) {
            d[2] = s[2] - lx * 0.2f; d[3] = s[3] + ly * 0.2f; d[4] = s[4] - lx * 0.35f;
            d[5] = s[5] + ly * 0.3f;
        }
    }
    return makeHeadPaths(segs);
}

HeadPaths bubuHeadWhileRubbing(float amount) {
    if (amount == 0) return bubuHead();
    if (amount == 1) return sideHead();
    float segs[9][6];
    for (int i = 0; i < 9; i++)
        for (int j = 0; j < 6; j++)
            segs[i][j] = mix(bubuHeadSegments[i][j], sideHeadSegments[i][j], amount);
    return makeHeadPaths(segs);
}

// ---------------------------------------------------------------------------
// Static detail paths (verbatim SVG data from bearScene.ts lines 155-217)
// ---------------------------------------------------------------------------
void pathCollar(Canvas2D &ctx) {
    ctx.moveTo(74, 145);
    ctx.quadraticCurveTo(118, 157, 167, 145);
    ctx.quadraticCurveTo(154, 154, 126, 156);
    ctx.bezierCurveTo(130, 161, 127, 168, 121, 168);
    ctx.bezierCurveTo(117, 168, 114, 165, 113, 162);
    ctx.bezierCurveTo(111, 168, 105, 170, 102, 165);
    ctx.quadraticCurveTo(99, 161, 102, 156);
    ctx.quadraticCurveTo(83, 153, 74, 145);
    ctx.closePath();
}
void pathSmile(Canvas2D &ctx) {
    ctx.moveTo(103, 113);
    ctx.bezierCurveTo(104, 117, 109, 117, 111, 113);
    ctx.bezierCurveTo(113, 117, 118, 117, 119, 113);
}
void pathEarClip(Canvas2D &ctx, float x, float y) {
    ctx.rect(0, 0, 240, 200);
    ctx.ellipse(x, y, earFurRadiusX, earFurRadiusY, nearEarTilt, 0, kTwoPi);
}
void pathCheekHitArea(Canvas2D &ctx, float x, float y) {
    ctx.ellipse(x, y, 24, 23, -0.15f, 0, kTwoPi);
}
void pathRubPaw(Canvas2D &ctx) {
    ctx.moveTo(-34, -20);
    ctx.bezierCurveTo(-24, -18, -13, -14, -5, -13);
    ctx.bezierCurveTo(1, -12, 6, -14, 10, -13);
    ctx.bezierCurveTo(15, -12, 15, -9, 13, -6);
    ctx.bezierCurveTo(11, -3, 16, -3, 17, 0);
    ctx.bezierCurveTo(20, 4, 16, 6, 13, 8);
    ctx.bezierCurveTo(11, 10, 16, 12, 15, 16);
    ctx.bezierCurveTo(14, 19, 10, 19, 6, 19);
    ctx.bezierCurveTo(3, 19, 4, 24, 0, 25);
    ctx.bezierCurveTo(-4, 26, -8, 22, -13, 22);
    ctx.bezierCurveTo(-20, 22, -26, 23, -34, 24);
}
void pathRubEyes(Canvas2D &ctx) {
    ctx.moveTo(66.6f, 97.7f);
    ctx.bezierCurveTo(70.1f, 97.5f, 74.4f, 98.8f, 77.8f, 100.3f);
    ctx.quadraticCurveTo(79.1f, 101.1f, 77.8f, 101.9f);
    ctx.bezierCurveTo(74.6f, 103.4f, 70.4f, 104.5f, 67.3f, 104.1f);
    ctx.quadraticCurveTo(66.3f, 103.9f, 67.3f, 103.2f);
    ctx.lineTo(71.7f, 101.3f);
    ctx.lineTo(66.6f, 99);
    ctx.quadraticCurveTo(65.6f, 98.2f, 66.6f, 97.7f);
    ctx.closePath();
    ctx.moveTo(130.4f, 97.9f);
    ctx.bezierCurveTo(126.8f, 97.5f, 122.5f, 98.5f, 118.6f, 100.2f);
    ctx.quadraticCurveTo(117.2f, 101, 118.6f, 101.8f);
    ctx.bezierCurveTo(122, 103.2f, 126, 104.3f, 129.3f, 103.9f);
    ctx.quadraticCurveTo(130.3f, 103.6f, 129.3f, 103);
    ctx.lineTo(125.1f, 101.1f);
    ctx.lineTo(130.5f, 99);
    ctx.quadraticCurveTo(131.5f, 98.2f, 130.4f, 97.9f);
    ctx.closePath();
}
void pathRubMouth(Canvas2D &ctx) {
    ctx.moveTo(94, 106.8f);
    ctx.bezierCurveTo(96, 104.7f, 98.5f, 104.7f, 100.6f, 106.7f);
}
void pathSweatDrop(Canvas2D &ctx) {
    ctx.moveTo(-2.5f, -1.8f);
    ctx.bezierCurveTo(-3.1f, 0.5f, -1.8f, 3.3f, 0.3f, 3.3f);
    ctx.bezierCurveTo(2.5f, 3.3f, 3.2f, 0.8f, 1.8f, -2.3f);
}

void HeadHitArea::replayPath(Canvas2D &ctx) const {
    ctx.beginPath();
    pathHeadWithEars(ctx, outline, leftEarX, rightEarX);
}
void HeadHitArea::replayCheek(Canvas2D &ctx) const {
    ctx.beginPath();
    if (hasCheek) pathCheekHitArea(ctx, cheekX, cheekY);
}

// ---------------------------------------------------------------------------
// Small head details (bearScene.ts lines 219-274)
// ---------------------------------------------------------------------------
namespace {

void drawBubuEar(Canvas2D &ctx, float x, float tilt, float y) {
    oval(ctx, x, y, 16, 16.5f, ink, tilt);
    oval(ctx, x, y, earFurRadiusX, earFurRadiusY, colorsFor(Character::BUBU).fur, tilt);
    oval(ctx, x, y + 1, 9.5f, 10, ink, tilt);
}

void drawRubbingPaw(Canvas2D &ctx, const HeadRubMotion &rub, Character character) {
    const C2DColor pawColor = character == Character::BUBU
        ? colorsFor(Character::YIER).fur : C2DColor::hex("#dba88e");
    ctx.save();
    ctx.setGlobalAlpha(ctx.globalAlpha() * rub.amount);
    ctx.translate(77 + rub.x * 0.09f - rub.y * 0.06f - 6 * (1 - rub.amount), 43 + rub.y * 0.12f);
    ctx.rotate(-0.1f + rub.y * 0.0035f - rub.x * 0.001f);
    ctx.scale(1, 0.76f + rub.y * 0.0013f);
    // TS: linear gradient x -34 (alpha 0) -> -23 (alpha 1) for fill AND stroke.
    // Approximation: 4 flat vertical bands at the gradient's band-mid alphas.
    struct Band { float x0, x1, a; };
    static const Band bands[4] = {
        {-34, -30.3333f, 0.1667f},
        {-30.3333f, -26.6667f, 0.5f},
        {-26.6667f, -23, 0.8333f},
        {-23, 20, 1.0f},
    };
    // fill: clip to the paw, paint the bands
    ctx.save();
    ctx.beginPath();
    pathRubPaw(ctx);
    ctx.closePath(); // TS fill() implicitly closes the open wrist edge
    ctx.clip();
    for (const Band &b : bands) {
        C2DColor c = pawColor;
        c.a = b.a;
        ctx.beginPath();
        ctx.rect(b.x0, -30, b.x1 - b.x0, 60);
        ctx.fill(c);
    }
    ctx.restore();
    // stroke: same alpha ramp, one clipped pass per band (open path, no wrist line)
    for (const Band &b : bands) {
        C2DColor c = ink;
        c.a = b.a;
        ctx.save();
        ctx.beginPath();
        ctx.rect(b.x0, -30, b.x1 - b.x0, 60);
        ctx.clip();
        ctx.beginPath();
        pathRubPaw(ctx);
        ctx.stroke(c, 2.6f);
        ctx.restore();
    }
    ctx.restore();
}

void drawSweatDrop(Canvas2D &ctx, float x, float y, float size, float opacity) {
    static const C2DColor sweatFill = C2DColor::hex("#a9e0f4");
    ctx.save();
    ctx.translate(x, y);
    ctx.scale(size, size);
    ctx.setGlobalAlpha(ctx.globalAlpha() * opacity);
    ctx.beginPath();
    pathSweatDrop(ctx);
    ctx.closePath(); // implicit close for fill (TS Path2D is open)
    ctx.fill(sweatFill);
    ctx.beginPath();
    pathSweatDrop(ctx);
    ctx.stroke(ink, 1.9f);
    ctx.restore();
}

void drawSweat(Canvas2D &ctx, const SweatMotion &sweat) {
    const float phase = fmodf(sweat.elapsedMs, 1500.0f) / 1500.0f;
    const float slide = smoothStep(phase / 0.88f);
    drawSweatDrop(ctx, 156 + 12 * slide, 72 + 16 * slide, mix(0.8f, 1.3f, slide),
                  sweat.opacity * (1 - smoothStep((phase - 0.82f) / 0.18f)));
    // 第一滴滑到太阳穴时，额头上又冒出一颗小汗滴。
    if (phase > 0.62f) {
        const float next = (phase - 0.62f) / 0.38f;
        drawSweatDrop(ctx, 148 + 4 * next, 68 + 6 * next, 0.8f,
                      sweat.opacity * sinf(kPi * next));
    }
}

// ---------------------------------------------------------------------------
// drawHead (bearScene.ts lines 288-503), deskIdle branches removed.
// gather/align stay as parameters (chair-driven in TS; callers pass 0).
// ---------------------------------------------------------------------------
struct HeadRenderResult {
    HeadHitArea hitArea;
    C2DMat transform;
    HeadPaths paths;
};

HeadRenderResult drawHead(Canvas2D &ctx, const PawPose &left, const PawPose *right,
                          float bothExtended, float neckLift, Character character, Facing facing,
                          const HeadRubMotion &rub, const SweatMotion *sweat,
                          const std::vector<BearPath> *bodyPaths, float gather = 0, float align = 0,
                          const Point *gazeOffset = nullptr) {
    const float rightReach = right ? right->reach : 0;
    const float rightTurn = rightReach * (right ? right->headTurn : 0);
    const float rightDip = rightReach * mix(0.22f, 0.78f, right ? right->headDip : 0);
    const float rightPress = right ? right->pressDepth : 0;
    const float leftKeyReach = left.reach - left.mouseReach;
    const float leftTurn = leftKeyReach * (1 - 0.48f * rightReach);
    const float leftPress = left.pressDepth * (1 - 0.48f * rightReach);
    const float dip = max(leftKeyReach, max(0.2f * left.mouseReach, rightDip));
    const bool centered = facing == Facing::Center;
    const bool lookingDown = facing != Facing::Left;
    const float headDrop = max(3 * leftKeyReach,
                               max(1.2f * left.mouseReach, rightReach * mix(0.7f, 5.8f, right ? right->headDip : 0)));
    const float rightForward = right ? right->forwardReach : 0;
    const float lean = 4 * max(left.forwardReach, rightForward) + 2 * min(left.forwardReach, rightForward);
    const float pressDrop = 1.5f * max(left.pressDepth, 0.53f * rightPress);
    // 双爪伸出时由躯干撑高颈部。触键时头仍然会跟着按键深度轻点。
    const float pairedNod = 1 + 1.4f * max(left.forwardReach, rightForward) + 0.8f * max(left.pressDepth, rightPress);
    const float keyNod = lookingDown ? 2 * max(leftKeyReach, rightReach) : 0;
    const float drop = mix(headDrop + lean + pressDrop, pairedNod, bothExtended) - neckLift + keyNod;
    // 右爪敲近键时只轻点头，越往外够才略微侧转，颈部仍贴着身体。
    const float angle = -0.035f * leftTurn - 0.018f * leftPress + 0.021f * rightTurn
        + 0.005f * rightPress * (right ? right->headTurn : 0);
    const float squeeze = rub.amount * clamp(0.30f + rub.y / 115, 0, 1);

    // deskIdle removed: idleDx/Dy/Rot = 0, idleScaleX/Y = 1.
    // TS rotateSelf takes degrees; the TS code converts rad->deg, so the net
    // rotation here is the radian value directly.
    C2DMat transform = C2DMat{}
        .translated(120 + 1.5f * align, 84 - 2.6f * align)
        .scaled(1 - 0.012f * align, 1 - 0.045f * align)
        .translated(-120, -84)
        .translated(
            120 + mix(-10 * leftTurn + 3.5f * rightTurn, -1.6f, rub.amount) + rub.x * 0.13f,
            145 + mix(drop, -neckLift, rub.amount) + rub.y * 0.075f)
        .rotated(angle * (1 - rub.amount) + rub.x * 0.00065f)
        .scaled((1 + 0.014f * squeeze) * 1, (1 - 0.028f * squeeze) * 1)
        .translated(-120, -145);
    if (facing == Facing::Right) transform = transform.translated(244, 0).scaled(-1, 1);

    ctx.save();
    ctx.transform(transform.a, transform.b, transform.c, transform.d, transform.e, transform.f);
    const bool isBubu = character == Character::BUBU;
    // eatPose cheekPuff branch dropped with deskIdle; puffHeadCheeks stays ported.
    const HeadPaths paths = centered ? bubuHead()
        : isBubu ? bubuHeadWhileRubbing(rub.amount) : sideHead();
    const float bubuLeftEarX = mix(66, 67, rub.amount);
    HeadHitArea hitArea;
    hitArea.outline = paths;
    if (centered) { hitArea.leftEarX = 69; hitArea.rightEarX = 175; }
    else if (!isBubu) { hitArea.leftEarX = 67; hitArea.rightEarX = nearEarX; }
    else if (rub.amount == 0) { hitArea.leftEarX = 66; hitArea.rightEarX = nearEarX; }
    else { hitArea.leftEarX = bubuLeftEarX; hitArea.rightEarX = nearEarX; }
    // 抬爪时按朝左的原帧排列耳朵、脸颊和视线。
    const bool mirrored = facing == Facing::Right;
    hitArea.hasCheek = !mirrored;
    if (centered) { hitArea.cheekX = 72; hitArea.cheekY = 129; }
    else { hitArea.cheekX = 57; hitArea.cheekY = 124; }
    hitArea.transform = ctx.getTransform();
    const float leftEarX = mirrored ? 57 : 85;
    const float leftEarY = mirrored ? 50 : 35;
    const float rightEarX = mix(centered ? 175 : nearEarX, mirrored ? 159 : 187, gather) + 2 * align;
    const float rightEarY = mix(40, mirrored ? 35 : 50, gather) + 2 * align;
    const BearColors &colors = colorsFor(character);
    if (isBubu) {
        drawBubuEar(ctx, mix(centered ? 69 : bubuLeftEarX, leftEarX, gather), -0.32f, mix(40, leftEarY, gather));
        drawBubuEar(ctx, rightEarX, centered ? 0.32f : nearEarTilt, rightEarY);
    } else {
        oval(ctx, mix(centered ? 69 : 67, leftEarX, gather), mix(41, leftEarY, gather),
             centered ? 15.6f : 15.2f, 15.8f, ink, -0.32f);
        if (centered) oval(ctx, rightEarX, rightEarY + 1, 15.6f, 15.8f, ink, 0.32f);
    }

    ctx.beginPath();
    pathHeadOutline(ctx, paths);
    ctx.fill(colors.fur);
    ctx.save();
    ctx.beginPath();
    pathHeadOutline(ctx, paths);
    ctx.clip();
    const float idleBlushX = (gazeOffset ? gazeOffset->x : 0) * 0.18f;
    const float blushDrop = lookingDown ? 2.5f : 0;
    const float rubFaceY = rub.y * 0.045f;
    const Point leftBlush = centered ? Point{72.5f, 129.5f + blushDrop} : Point{
        mix(56.5f + idleBlushX, 53, rub.amount), mix(128 + blushDrop, 120, rub.amount) + rubFaceY};
    const Point rightBlush = centered ? Point{171.5f, 129.5f + blushDrop} : Point{
        mix(155.5f + idleBlushX, 144, rub.amount), mix(130.5f + blushDrop, 117, rub.amount) + rubFaceY};
    oval(ctx, mix(leftBlush.x, mirrored ? 82 : 65, gather) - 7 * align,
         mix(leftBlush.y, mirrored ? 124 : 112, gather) - 0.5f * align,
         centered ? 14.5f : 14.2f, centered ? 14.7f : 14.8f, colors.blush, centered ? 0 : -0.19f);
    oval(ctx, mix(rightBlush.x, mirrored ? 179 : 162, gather) - 7 * align,
         mix(rightBlush.y, mirrored ? 112 : 124, gather) + 3 * align,
         centered ? 14.5f : 14.7f, centered ? 14.7f : 14.6f, colors.blush);
    ctx.restore();
    if (isBubu) {
        ctx.save();
        if (!centered) {
            ctx.beginPath();
            pathEarClip(ctx, rightEarX, rightEarY); // gather==0, eatEarR==0
            ctx.clip(true);
        }
        ctx.beginPath();
        pathHeadCheeks(ctx, paths);
        ctx.stroke(ink, outlineWidth);
        // 下巴描边保持同一宽度，进入胸口或手臂的部分由身体轮廓裁掉。
        const C2DMat toHead = transform.inverse();
        if (bodyPaths) {
            for (const BearPath &body : *bodyPaths) {
                ctx.beginPath();
                ctx.rect(0, 0, 240, 220);
                body.replay(ctx, &toHead);
                ctx.clip(true);
            }
        }
        ctx.beginPath();
        pathHeadChin(ctx, paths);
        ctx.stroke(ink, outlineWidth);
        ctx.restore();
    } else {
        ctx.beginPath();
        pathHeadOutline(ctx, paths);
        ctx.stroke(ink, outlineWidth);
    }

    if (!isBubu && !centered) oval(ctx, rightEarX, rightEarY, 16.6f, 16.1f, ink, 0.35f);
    if (rub.amount < 1) {
        ctx.save();
        ctx.setGlobalAlpha(ctx.globalAlpha() * (1 - rub.amount));
        const float baseGazeX = centered ? 11 : -2 * leftTurn - 0.7f * left.mouseReach + 1.2f * rightTurn;
        const float baseGazeY = 2.5f * dip + (lookingDown ? 6 : 0);
        const float gazeX = baseGazeX + (gazeOffset ? gazeOffset->x : 0);
        const float gazeY = baseGazeY + (gazeOffset ? gazeOffset->y : 0);
        ctx.translate(mix(gazeX, mirrored ? 20 : 4, gather) - 7 * align, mix(gazeY, -7, gather) - align);
        if (gather > 0) {
            ctx.translate(111, 109);
            ctx.rotate((mirrored ? -0.12f : 0.12f) * gather);
            ctx.translate(-111, -109);
        }
        // deskIdle eye/mouth variants dropped: plain eyes + smile remain.
        oval(ctx, 84.5f, centered ? 109 : 108.5f, centered ? 7 : 6.9f, 7.2f, ink);
        oval(ctx, 137.5f, centered ? 109 : 109.5f, centered ? 7 : 7.1f, 7.2f, ink);
        ctx.beginPath();
        pathSmile(ctx);
        ctx.stroke(ink, 2.9f);
        ctx.restore();
    }
    if (sweat && sweat->opacity > 0) drawSweat(ctx, *sweat);
    if (rub.amount > 0) {
        ctx.save();
        ctx.setGlobalAlpha(ctx.globalAlpha() * rub.amount);
        ctx.translate(0, rubFaceY);
        ctx.beginPath();
        pathRubEyes(ctx);
        ctx.fill(ink);
        ctx.beginPath();
        pathRubMouth(ctx);
        ctx.stroke(ink, 1.65f);
        ctx.restore();
        drawRubbingPaw(ctx, rub, character);
    }
    ctx.restore();
    return {hitArea, transform, paths};
}

// ---------------------------------------------------------------------------
// Torso / paws (bearScene.ts lines 505-777)
// ---------------------------------------------------------------------------
Point shoulderUnderHead(Point shoulder, Point control, float overlap) {
    const float length = hypotf(shoulder.x - control.x, shoulder.y - control.y);
    return mixPoint(shoulder, control, -overlap * min(1.0f, 15.0f / length));
}

BearPath drawTorso(Canvas2D &ctx, const PawPose &left, const PawPose *right, float neckLift,
                   float overlap, Character character) {
    const Point armpit = left.armpit;
    BearPath edge;
    edge.moveTo(armpit.x, armpit.y);
    edge.bezierCurveTo(armpit.x - 1, armpit.y + 7, 75, 196, 80, 201);
    edge.lineTo(148, 201);
    if (right) {
        const float x = 240 - right->armpit.x;
        const float y = right->armpit.y;
        edge.bezierCurveTo(165, 196, x + 1, y + 7, x, y);
    } else {
        const float rest = 1 - (left.reach - left.mouseReach);
        const Point shoulder{157, 145};
        const Point shoulderControl{173 - 6 * rest, 148 + 2 * rest};
        edge.bezierCurveTo(155, 191, 158 - 8 * rest, 177 + 9 * rest, 158 - 11 * rest, 164 + 16 * rest);
        edge.bezierCurveTo(164 - 12 * rest, 172 + 15 * rest, 177 - 6 * rest, 171 + 16 * rest, 179 - 8 * rest, 163 + 14 * rest);
        edge.bezierCurveTo(182 - 10 * rest, 155 + 10 * rest, shoulderControl.x, shoulderControl.y, shoulder.x, shoulder.y);
        if (overlap > 0) {
            const Point underHead = shoulderUnderHead(shoulder, shoulderControl, overlap);
            edge.lineTo(underHead.x, underHead.y);
        }
    }

    // 胸腹顶部与前爪相接的边缘藏在角色内部，只填色。
    BearPath torso = edge;
    if (right)
        torso.bezierCurveTo(238 - right->armpit.x, right->armpit.y - 5, 162, 153 - neckLift, 157, 145 - neckLift);
    torso.bezierCurveTo(134, 139 - neckLift, 104, 139 - neckLift, 82, 145 - neckLift);
    torso.bezierCurveTo(78, 153 - neckLift, armpit.x + 2, armpit.y - 5, armpit.x, armpit.y);
    torso.closePath(); // endpoint == start; TS fill closes implicitly
    ctx.beginPath();
    torso.replay(ctx);
    ctx.fill(colorsFor(character).fur);
    ctx.beginPath();
    edge.replay(ctx);
    ctx.stroke(ink, outlineWidth);
    return torso;
}

constexpr float palmRadius = 11.5f;
constexpr float crossover = 0.5f;

Point aRestPoint() {
    static const Point p = [] {
        const C2DPoint k = referenceKeyPoint(0);
        return transformPoint(sceneToBear(), k.x, k.y);
    }();
    return p;
}

PawPose poseLongReach(PawPose pose, float keyY, float bothExtended) {
    // 够到前排时，胸侧和肩线一起向键面靠近，手臂只用一条连续的轮廓。
    const float amount = smoothStep((keyY - 193) / 5) * smoothStep((pose.palm.y - 160) / 25)
        * (1 - pose.mouseReach);
    if (amount == 0) return pose;

    const Point palm = pose.palm;
    const Point root{77 + clamp((palm.x - 63) * 0.18f, -6, 11), 160};
    const float span = hypotf(palm.x - root.x, max(8.0f,palm.y - root.y));
    const float angle = atan2f(root.x - palm.x, max(8.0f,palm.y - root.y));
    const Point across{cosf(angle), sinf(angle)};
    const Point along{-across.y, across.x};
    const Point shoulder{root.x - 10, 150 - 4 * bothExtended};
    const Point armpit{root.x + 12 * across.x, 168 + 2 * max(0.0f,across.y)};
    Point shoulderGuide = offset(offset(root, across, -14), along, min(12.0f,span * 0.29f));
    shoulderGuide.y = max(shoulder.y + 9, shoulderGuide.y + 4);

    pose.shoulder = mixPoint(pose.shoulder, shoulder, amount);
    pose.outerControl = mixPoint(pose.outerControl, shoulderGuide, amount);
    pose.armpit = mixPoint(pose.armpit, armpit, amount);
    pose.innerControl = mixPoint(pose.innerControl, offset(armpit, along, min(12.0f,span * 0.28f)), amount);
    pose.angle = mix(pose.angle, angle, amount);
    pose.palmRadius = pose.palmRadius + 1.2f * amount;
    pose.palmTangent = mix(pose.palmTangent, clamp(span * 0.3f, 6, 13), amount);
    pose.forwardReach = amount;
    return pose;
}

PawPose poseCenterReach(PawPose pose, float keyX, float keyY, float bothExtended) {
    const float amount = smoothStep((keyX - 85) / 12) * smoothStep((keyY - 190) / 4)
        * smoothStep((pose.reach - 0.2f) / 0.45f) * (1 - pose.mouseReach);
    if (amount == 0) return pose;

    // 往键盘中间伸时，肩线和爪尖用同一个方向，内侧轮廓独立于躯干侧边。
    const Point palm = pose.palm;
    const float radius = pose.palmRadius;
    // 双爪同时够中间的键时，肩位略向两侧打开，胸口仍露在两条手臂之间。
    const Point root{
        82 + clamp((palm.x - 82) * 0.65f, 0, 25) - 12 * bothExtended,
        min(148 - 3.5f * bothExtended, palm.y - 10)};
    const float span = max(1e-6f, hypotf(palm.x - root.x, palm.y - root.y));
    const float angle = atan2f(root.x - palm.x, palm.y - root.y);
    const Point across{cosf(angle), sinf(angle)};
    const Point guide = mixPoint(root, palm, 0.4f);
    // 内侧描边从胸前起笔，让上臂融进胸口，双爪并用时中间仍有留白。
    const Point innerRoot = mixPoint(root, palm, min(0.38f, 15 / span));
    const Point innerGuide = mixPoint(root, palm, 0.53f);
    pose.shoulder = mixPoint(pose.shoulder, offset(root, across, -radius - 0.6f), amount);
    pose.innerShoulder = mixPoint(pose.armpit, offset(innerRoot, across, radius + 0.6f), amount);
    pose.hasInnerShoulder = true;
    pose.outerControl = mixPoint(pose.outerControl, offset(guide, across, -radius), amount);
    pose.innerControl = mixPoint(pose.innerControl, offset(innerGuide, across, radius), amount);
    pose.chest = mixPoint(pose.chest, {root.x, root.y - 7}, amount);
    pose.angle = mix(pose.angle, angle, amount);
    pose.palmTangent = mix(pose.palmTangent, span * 0.32f, amount);
    return pose;
}

BearPath drawFrontPaw(Canvas2D &ctx, const PawPose &pose, float overlap, Character character) {
    const Point palm = pose.palm;
    const Point shoulder = pose.shoulder;
    const Point outerControl = pose.outerControl;
    const Point innerShoulder = pose.hasInnerShoulder ? pose.innerShoulder : pose.armpit;
    const Point innerControl = pose.innerControl;
    const Point chest = pose.chest;
    const float angle = pose.angle;
    const float radius = pose.palmRadius;
    const float palmTangent = pose.palmTangent;
    const float acrossX = cosf(angle);
    const float acrossY = sinf(angle);
    const float pawOffsetX = acrossX * radius;
    const float pawOffsetY = acrossY * radius;
    const float outerX = palm.x - pawOffsetX;
    const float outerY = palm.y - pawOffsetY;
    const float innerX = palm.x + pawOffsetX;
    const float innerY = palm.y + pawOffsetY;
    const float tangentX = acrossY * palmTangent;
    const float tangentY = acrossX * palmTangent;

    BearPath arm;
    const Point underHead = shoulderUnderHead(shoulder, outerControl, overlap);
    arm.moveTo(underHead.x, underHead.y);
    if (overlap > 0) arm.lineTo(shoulder.x, shoulder.y);
    arm.bezierCurveTo(outerControl.x, outerControl.y, outerX + tangentX, outerY - tangentY, outerX, outerY);
    // 圆掌和两侧轮廓相切。够键时肩线前移，掌的宽度和圆度保持一致。
    arm.arc(palm.x, palm.y, radius, angle - kPi, angle, true);
    arm.bezierCurveTo(innerX + tangentX, innerY - tangentY, innerControl.x, innerControl.y,
                      innerShoulder.x, innerShoulder.y);

    // 填色延伸到胸口内部，抬爪过程中肩部和胸口也会相接。
    BearPath filledArm = arm;
    filledArm.lineTo(chest.x, chest.y);
    filledArm.closePath();
    ctx.beginPath();
    filledArm.replay(ctx);
    ctx.fill(colorsFor(character).fur);
    ctx.beginPath();
    arm.replay(ctx);
    ctx.stroke(ink, outlineWidth);
    return filledArm;
}

PawPose posePaw(const PawMotion *motion, float reach, bool mirrored, float bothExtended,
                const C2DMat &toBear) {
    const float pressDepth = motion ? motion->pressDepth : 0;
    const float mouseGrip = motion ? motion->mouseGrip : 0;
    const float mouseReach = mouseGrip * reach;
    const float lift = sinf(kPi * reach);
    const float lowered = powf(max(0.0f,1 - reach / crossover), 2);
    Point reference = aRestPoint();
    if (pressDepth != 0) {
        const C2DPoint k = referenceKeyPoint(pressDepth);
        reference = transformPoint(sceneToBear(), k.x, k.y);
    }
    const Point key = motion ? transformPoint(toBear, motion->aim.x, motion->aim.y) : aRestPoint();
    const float x = mirrored ? 240 - key.x : key.x;
    const float dx = x - reference.x;
    // 保留 A 键的原姿势，并在相邻键之间平滑过渡到随肩至掌方向变化的轮廓。
    const float weight = (mirrored ? 1 : clamp(hypotf(dx, key.y - reference.y) / 11, 0, 1))
        * clamp(reach / 0.42f, 0, 1);
    const float oldAcross = clamp(dx, -42, 55) * reach;
    const float oldAngle = clamp(0.3f - dx * 0.028f, -0.95f, 1.02f);
    const float oldContactX = x + 4 + 10 * (sinf(oldAngle) - sinf(0.3f));
    const float oldContactY = key.y - 10 + 10 * (cosf(0.3f) - cosf(oldAngle));
    // 握鼠标时肩位朝键盘左侧打开，掌心搭在鼠标背上。
    const float keyRootX = 76 + clamp((x - 76) * 0.45f, mirrored ? -7 : -15, 19) * reach;
    const float rootX = mix(keyRootX, 62, mouseReach);
    const float shoulderForward = 7 * clamp((key.y - 184) / 28, 0, 1) * reach;
    const float rootY = 143 - max(0.0f,74 - rootX) * 0.3f + clamp((key.y - 185) * 0.1f, -2.2f, 2.6f) * reach
        + shoulderForward;
    const float targetX = x - rootX;
    const float targetY = key.y - rootY;
    const float targetLength = max(1e-6f, hypotf(targetX, targetY));
    const float contactX = mix(oldContactX, x - 10.5f * (1 - mouseGrip) * targetX / targetLength, weight);
    const float contactY = mix(oldContactY, key.y - 10.5f * (1 - mouseGrip) * targetY / targetLength, weight);
    // 取鼠标时肩膀先靠过去，前爪随后向下搭到鼠标背上。
    const float horizontalTravel = mix(reach, powf(reach, 1.5f), mouseGrip);
    const float forwardTravel = mix(powf(reach, 4), powf(reach, 3), mouseGrip);
    const Point palm{
        79 + (contactX - 79) * horizontalTravel,
        // 抬起阶段先离开后沿，再往各排不同深度落下。
        155 + (reference.y - 10 - 155) * reach + (contactY - reference.y + 10) * forwardTravel
            - 18 * lift + 28 * lowered};
    const float angle = mix(oldAngle + (-1.05f - oldAngle) * (1 - reach),
                            atan2f(rootX - palm.x, max(8.0f,palm.y - rootY)), weight);
    const float normalX = cosf(angle);
    const float normalY = sinf(angle);
    const float alongX = -normalY;
    const float alongY = normalX;
    const float length = max(2.0f,(palm.x - rootX) * alongX + (palm.y - rootY) * alongY);
    // 短行程的控制点跟着臂长缩短，前缘和内侧都顺着前臂走。
    const float outerRootY = mix(rootY - 12.5f * normalY, 143, mouseReach);
    const Point shoulder{rootX - 12.5f * normalX, outerRootY - shoulderForward * (1 - mouseReach)};
    const float shoulderRun = length * 0.46f;
    const float sideCurve = clamp((length - 22) * 0.16f, 0, 7);
    const float armpitRun = min(13.0f,length * 0.26f);
    const Point armpit{rootX + 11.2f * normalX + armpitRun * alongX,
                       rootY + 11.2f * normalY + armpitRun * alongY};
    const float insideRun = (length - armpitRun) * 0.37f;
    const Point oldShoulder{73 - 2 * reach + 0.32f * oldAcross, 141 + 8 * reach};
    const Point oldArmpit{
        86 - 6 * reach + 0.27f * oldAcross,
        148 + 14 * reach - 4 * lift + 23 * lowered + clamp(contactY - reference.y + 10, -12, 12) * 0.3f * reach};
    PawPose pose;
    pose.palm = palm;
    pose.reach = reach;
    pose.angle = angle;
    pose.pressDepth = pressDepth;
    pose.mouseReach = mouseReach;
    pose.palmRadius = mix(palmRadius, 9.4f, mouseReach);
    pose.shoulder = mixPoint(oldShoulder, shoulder, weight);
    pose.outerControl = mixPoint(
        {oldShoulder.x - 12 - 5 * reach, oldShoulder.y + 7},
        {shoulder.x + shoulderRun * alongX - sideCurve * normalX,
         outerRootY + shoulderRun * alongY - sideCurve * normalY},
        weight);
    pose.armpit = mixPoint(oldArmpit, armpit, weight);
    pose.innerControl = mixPoint(
        {oldArmpit.x - 3, oldArmpit.y - 3 + 10 * reach},
        {armpit.x + insideRun * alongX - sideCurve * normalX * 0.35f,
         armpit.y + insideRun * alongY - sideCurve * normalY * 0.35f},
        weight);
    pose.chest = {mix(100, 110, weight), mix(146, 140, weight)};
    pose.palmTangent = mix(8 + 6 * reach, min(13.0f,length * 0.32f), weight);
    pose.headTurn = clamp((115 - x) / 84, 0, 1);
    pose.headDip = clamp((key.y - 165) / 43, 0, 1);
    pose.forwardReach = 0;
    pose = poseLongReach(pose, key.y, bothExtended);
    return poseCenterReach(pose, x, key.y, bothExtended);
}

void positionShoulder(PawPose &pose, float neckLift, float frontOverlap = 0) {
    // 每帧的爪姿独立生成。先让肩根随颈部抬起，再确定胸前的轮廓。
    pose.shoulder.x += 0.48f * neckLift;
    pose.shoulder.y -= 1.4f * neckLift;
    pose.outerControl.x += 0.15f * neckLift;
    pose.outerControl.y -= 0.45f * neckLift;
    pose.chest.y -= neckLift;
    if (frontOverlap == 0) return;
    // 镜像爪的 x 朝胸口增大。身侧藏在爪后，手臂的内线在胸前单独收笔。
    const Point shoulder{76, 145 - neckLift};
    const Point innerShoulder{94, 157 - neckLift};
    const float angle = atan2f(86 - pose.palm.x, max(10.0f,pose.palm.y - shoulder.y));
    const Point across{cosf(angle), sinf(angle)};
    const Point innerPalm = offset(pose.palm, across, pose.palmRadius);
    const Point outerPalm = offset(pose.palm, across, -pose.palmRadius);
    Point innerGuide = mixPoint(innerShoulder, innerPalm, 0.45f);
    innerGuide.y += 2;
    pose.innerShoulder = mixPoint(pose.hasInnerShoulder ? pose.innerShoulder : pose.armpit,
                                  innerShoulder, frontOverlap);
    pose.hasInnerShoulder = true;
    pose.armpit = mixPoint(pose.armpit, {72, 143 - neckLift}, frontOverlap);
    pose.innerControl = mixPoint(pose.innerControl, innerGuide, frontOverlap);
    pose.shoulder = mixPoint(pose.shoulder, shoulder, frontOverlap);
    pose.outerControl = mixPoint(pose.outerControl, mixPoint(shoulder, outerPalm, 0.45f), frontOverlap);
    pose.angle = mix(pose.angle, angle, frontOverlap);
}

void drawPaws(Canvas2D &ctx, const PawPose &left, const PawPose *right, bool above, float overlap,
              std::vector<BearPath> *bodyPaths, Character character) {
    if ((left.reach >= crossover) == above) {
        // 握鼠标时肩位向外打开，把轮廓延伸到脸颊后方，转头够键时也能接上身体。
        BearPath paw = drawFrontPaw(ctx, left, max(overlap, left.mouseReach), character);
        if (bodyPaths) bodyPaths->push_back(paw);
    }
    if (right && (right->reach >= crossover) == above) {
        ctx.save();
        ctx.translate(240, 0);
        ctx.scale(-1, 1);
        BearPath paw = drawFrontPaw(ctx, *right, overlap, character);
        ctx.restore();
        if (bodyPaths) {
            BearPath mirrored;
            mirrored.addPath(paw, rightPawMirror);
            bodyPaths->push_back(mirrored);
        }
    }
}

// TS sets fillStyle/strokeStyle/lineWidth/lineCap/lineJoin here; Canvas2D takes
// colors/widths per call and always strokes round, so only the transform remains.
void applyBearStyle(Canvas2D &ctx, const C2DMat &transform, Character character) {
    (void)character;
    ctx.transform(transform.a, transform.b, transform.c, transform.d, transform.e, transform.f);
}

} // namespace

// ---------------------------------------------------------------------------
// Workstation + simplified drawBearScene (bearScene.ts lines 791-1062)
// ---------------------------------------------------------------------------
void drawWorkstation(Canvas2D &ctx, const Workstation &workstation, Character character, float opacity) {
    if (opacity == 0) return;
    ctx.save();
    ctx.setGlobalAlpha(ctx.globalAlpha() * opacity);
    drawKeyboard(ctx, workstation.pressDepths, character, workstation.devicesFacePet,
                 workstation.keyboardLayout);
    drawMouse(ctx, workstation.mouse, character == Character::YIER, workstation.devicesFacePet,
              workstation.mouseButtons);
    ctx.restore();
}

HeadHitArea drawBearScene(Canvas2D &ctx, const PawMotion *leftMotion, const PawMotion *rightMotion,
                          const Workstation &workstation, Character character, Facing facing,
                          const HeadRubMotion &rub, const SweatMotion *sweat,
                          float workstationOpacity, const Point *gazeOffset, float typingLean) {
    // chair == nullptr, deskIdle == null, seatBlend == 0, characterOnly == false:
    // pawFree == 1, no nosePick lift, no chair camera/scoop/fishing overlays.
    const MousePosition &mouse = workstation.mouse;
    const float leftReach = smoothStep(leftMotion ? leftMotion->swing : 0);
    const float rightReach = smoothStep(rightMotion ? rightMotion->swing : 0);
    const float mouseReach = leftReach * (leftMotion ? leftMotion->mouseGrip : 0);
    const float leftKeyReach = leftReach - mouseReach;
    const float bothExtended = smoothStep(min(leftKeyReach, rightReach) / 0.86f);
    const float neckLift = 5 * bothExtended;

    // 上身绕坐姿下方倾向鼠标或长键盘的主打字区，双爪用新坐标换算落点，仍能对准鼠标和键帽。
    // TS DOMMatrix.rotate takes degrees.
    const float lean = mouseReach * (1 - 0.18f * rightReach);
    const float towardMouse = 15 + (mouseHome.x - mouse.x) * 0.25f;
    C2DMat bodyTransform = bearToScene();
    if (lean > 0)
        bodyTransform = bodyTransform
            .translated(-towardMouse * lean, (1.6f + (mouse.y - mouseHome.y) * 0.1f) * lean)
            .translated(120, 172).rotated(-6 * lean * kDeg2Rad).translated(-120, -172);
    const float typingShiftX = typingLean > 0
        ? typingShiftFor(workstation.keyboardLayout, workstation.devicesFacePet)
            * typingLean * (1 - mouseReach)
        : 0;
    if (typingShiftX != 0) {
        bodyTransform = bodyTransform
            .translated(typingShiftX, fabsf(typingShiftX) * 0.05f)
            .translated(120, 178).rotated(typingShiftX * 0.15f * kDeg2Rad).translated(-120, -178);
    }
    C2DMat toBear = bodyTransform.inverse();
    float frontOverlap = 0;
    if (rightMotion && rightReach > 0) {
        // 够右上角时重心先跟向键帽，避免前爪从脸颊下方横拉出去。
        const Point target = transformPoint(toBear, rightMotion->aim.x, rightMotion->aim.y);
        const float outward = smoothStep((target.x - 161) / 47);
        const float backRow = 1 - smoothStep((target.y - 190) / 24);
        frontOverlap = smoothStep((target.x - 145) / 30) * backRow * smoothStep((rightReach - 0.12f) / 0.5f);
        const float shift = rightReach * outward * backRow * (1 - 0.45f * leftReach);
        const float extraShift = max(0.0f,16 * shift - max(0.0f,typingShiftX));
        if (extraShift > 0) {
            bodyTransform = bodyTransform.translated(extraShift, 0)
                .translated(120, 195).rotated(extraShift * 0.25f * kDeg2Rad).translated(-120, -195);
            toBear = bodyTransform.inverse();
        }
    }
    PawPose left = posePaw(leftMotion, leftReach, false, bothExtended, toBear);
    PawPose rightStorage;
    PawPose *right = nullptr;
    if (rightMotion && rightReach > 0) {
        rightStorage = posePaw(rightMotion, rightReach, true, bothExtended, toBear);
        right = &rightStorage;
    }
    positionShoulder(left, neckLift);
    if (right) positionShoulder(*right, neckLift, frontOverlap);
    const Facing headFacing = rub.amount > 0 ? Facing::Left : facing;
    // 头抬高时肩线向上延伸一小段，身体下方的轮廓仍沿用坐姿。
    const float shoulderOverlap = rub.amount * clamp(-rub.y / 55, 0, 1);
    const C2DMat &bodyInScene = bodyTransform;
    // deskIdle removed: torsoDx == torsoDy == 0, collarVis == 1.

    // drawSceneChair / swivel chair dropped (chair mode is out of scope).
    ctx.save();
    // 常规坐姿下将键盘后方的躯干裁在键盘高度内，避免 104/108 布局向鼠标极限前倾时躯干底边从键盘下方露出。
    const bool bodyClip = workstationOpacity > 0;
    if (bodyClip) clipAboveKeyboard(ctx, 20);
    applyBearStyle(ctx, bodyInScene, character);
    // TS localBodies: tracked for 布布 always, for 一二 only while rubbing (noodle dropped).
    const bool trackBodies = character == Character::BUBU
        || (character == Character::YIER && rub.amount > 0);
    std::vector<BearPath> bodyPaths;
    {
        ctx.save(); // TS seatBlend alpha wrapper; seatBlend == 0 -> alpha unchanged
        BearPath torso = drawTorso(ctx, left, right, neckLift, shoulderOverlap, character);
        if (trackBodies) bodyPaths.push_back(torso);
        drawPaws(ctx, left, right, false, shoulderOverlap, trackBodies ? &bodyPaths : nullptr, character);
        ctx.restore();
    }
    if (character == Character::YIER) {
        ctx.save();
        if (rub.amount > 0 && !bodyPaths.empty()) {
            ctx.beginPath();
            for (const BearPath &path : bodyPaths) path.replay(ctx);
            ctx.clip();
        }
        // chair headAlign == 0, seatBlend == 0, idleCollarLift == 0.
        ctx.translate(rub.x * 0.065f, -neckLift + min(0.0f,rub.y * 0.075f));
        ctx.beginPath();
        pathCollar(ctx);
        ctx.fill(ink);
        ctx.restore();
    }
    ctx.restore();

    // 桌面固定在键盘所在的位置。fishing desk / feet / scoop dropped.
    drawWorkstation(ctx, workstation, character, workstationOpacity);

    ctx.save();
    applyBearStyle(ctx, bodyInScene, character);
    ctx.save(); // TS (1-seatBlend)*pawFree alpha wrapper == 1
    drawPaws(ctx, left, right, true, shoulderOverlap, trackBodies ? &bodyPaths : nullptr, character);
    ctx.restore();
    const HeadRenderResult head = drawHead(ctx, left, right, bothExtended, neckLift, character,
                                           headFacing, rub, sweat,
                                           trackBodies ? &bodyPaths : nullptr, 0, 0, gazeOffset);
    ctx.restore();
    // nosePick / chair hands / idle overlays dropped.
    return head.hitArea;
}