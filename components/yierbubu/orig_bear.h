#pragma once
// orig_bear.h — C++17 port of the core character renderer of the MIT-licensed
// RedIce007/YIERBUBU desktop pet (https://github.com/RedIce007/YIERBUBU),
// src/bearScene.ts. Original TypeScript (c) RedIce007, MIT license; this port
// keeps the same license terms. Constants are copied verbatim.
//
// Scope / differences vs. the TypeScript original:
//  * Path2D does not exist in canvas2d.h: every static TS Path2D is a replay
//    function (pathCollar, pathSmile, pathRubPaw, ...). Dynamic per-frame paths
//    (torso, arms) are recorded in an internal command buffer in orig_bear.cpp.
//  * drawBearScene is SIMPLIFIED: no chair (chair == nullptr, seatBlend == 0,
//    no swivel chair / fishing desk / feet / scoop / characterOnly chair parts)
//    and no deskIdle parameter at all — the board shows captured sprites for
//    the phone/tea/boba/noodle/drumstick/sleep/whistle/nosePick idle states, so
//    every deskIdle branch of drawHead/drawBearScene is dropped.
//  * drawRubbingPaw's createLinearGradient wrist fade is approximated with
//    4 flat vertical alpha bands (0.17 / 0.5 / 0.83 / 1.0 across x -34..-23).
//  * ctx.arc (paw pad semicircle) is flattened into line segments (~0.25 rad).
//  * fillStyle/strokeStyle/lineWidth state does not exist in Canvas2D: colors
//    and widths are passed explicitly at each fill/stroke; applyBearStyle only
//    applies the transform (round caps/joins are inherent to Canvas2D).
//  * Clipping relies on Canvas2D::save/restore restoring clip masks (the
//    restore-clip fix in canvas2d.cpp); every clipped section is save/restore
//    scoped, matching TS ctx.save()/ctx.clip()/ctx.restore().
//    Callers should call Canvas2D::beginFrame() once per frame: the clip mask
//    pool is only reclaimed there.
//  * HeadHitArea.path/cheek (Path2D in TS) become replayable descriptors:
//    outline + ear ellipses / cheek ellipse, replayPath()/replayCheek().
//  * bearToScene/sceneToBear are functions returning const refs because
//    keyboardCenterX() in orig_devices.h is a function, not a constant.

#include "canvas2d.h"
#include "orig_devices.h"
#include <stdint.h>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// bearScene.ts top-level constants
// ---------------------------------------------------------------------------
struct BearSceneSize { int width; int height; };
inline constexpr BearSceneSize scene{600, 500};

extern const C2DColor ink; // '#48241c'

struct BearColors { C2DColor fur, blush; };
// TS colors: 一二 { fur:'#fffefd', blush:'#ffc2bb' }, 布布 { fur:'#e4ad92', blush:'#feca8c' }
const BearColors &colorsFor(Character character);

constexpr float outlineWidth = 3.6f;

const C2DMat &bearToScene(); // translate(keyboardCenterX-7,318).scale(2).translate(-120,-150)
const C2DMat &sceneToBear(); // inverse of bearToScene

struct Point { float x = 0, y = 0; };

struct PawMotion {
    Point aim;
    float swing = 0;
    float pressDepth = 0;
    float mouseGrip = 0; // TS optional mouseGrip
};

struct HeadRubMotion {
    float x = 0, y = 0;
    float amount = 0;
};

struct SweatMotion {
    float elapsedMs = 0;
    float opacity = 0;
};

// ---------------------------------------------------------------------------
// Head geometry. TS HeadPaths { outline, cheeks, chin } are three Path2Ds built
// from one segment table; here the table IS the path set and the three replay
// functions below derive outline / cheeks / chin exactly like makeHeadPaths:
//   cheeks = M seg0 C seg1..seg6        (open)
//   chin   = M seg6.end C seg7 seg8     (open)
//   outline= cheeks + chin + Z          (closed)
// seg[0] holds the start point (first 2 floats), seg[1..8] cubic segments.
// ---------------------------------------------------------------------------
struct HeadPaths {
    float seg[9][6];
};

extern const float sideHeadSegments[9][6];
extern const float bubuHeadSegments[9][6];
HeadPaths makeHeadPaths(const float segments[9][6]);
const HeadPaths &sideHead();
const HeadPaths &bubuHead();
HeadPaths puffHeadCheeks(const float base[9][6], float puff);
HeadPaths bubuHeadWhileRubbing(float amount);

void pathHeadOutline(Canvas2D &ctx, const HeadPaths &paths);
void pathHeadCheeks(Canvas2D &ctx, const HeadPaths &paths);
void pathHeadChin(Canvas2D &ctx, const HeadPaths &paths);
// outline + both ear ellipses (y=40, r=16.5, tilts -0.32 / nearEarTilt)
void pathHeadWithEars(Canvas2D &ctx, const HeadPaths &paths, float leftEarX, float rightEarX);

constexpr float nearEarX = 173;
constexpr float nearEarTilt = 0.35f;
constexpr float earFurRadiusX = 13;
constexpr float earFurRadiusY = 13.5f;

// rect(0,0,240,200) minus the ear-fur ellipse; used with evenodd clip.
void pathEarClip(Canvas2D &ctx, float x, float y);
inline void pathBubuHeadStrokeClip(Canvas2D &ctx) { pathEarClip(ctx, nearEarX, 40); }
// ellipse(x, y, 24, 23, -0.15)
void pathCheekHitArea(Canvas2D &ctx, float x, float y);

// TS HeadHitArea { path: Path2D, cheek?: Path2D, transform: DOMMatrix }.
struct HeadHitArea {
    HeadPaths outline{};
    float leftEarX = 0, rightEarX = 0; // ear ellipses at y=40, r=16.5
    bool hasCheek = false;
    float cheekX = 0, cheekY = 0;
    C2DMat transform;                // device-space ctx transform when head drawn
    void replayPath(Canvas2D &ctx) const;  // beginPath + outline + ears
    void replayCheek(Canvas2D &ctx) const; // beginPath + cheek ellipse (if any)
};

// ---------------------------------------------------------------------------
// Static detail paths (replay into the current path; open unless noted).
// ---------------------------------------------------------------------------
void pathCollar(Canvas2D &ctx);    // closed
void pathSmile(Canvas2D &ctx);     // open, stroke only
void pathRubPaw(Canvas2D &ctx);    // open; caller closePath() before fill
void pathRubEyes(Canvas2D &ctx);   // two closed subpaths
void pathRubMouth(Canvas2D &ctx);  // open, stroke only
void pathSweatDrop(Canvas2D &ctx); // open; caller closePath() before fill

// ---------------------------------------------------------------------------
// Paw pose (TS PawPose). innerShoulder is TS-optional.
// ---------------------------------------------------------------------------
struct PawPose {
    Point palm, shoulder, outerControl, armpit;
    bool hasInnerShoulder = false;
    Point innerShoulder;
    Point innerControl, chest;
    float reach = 0;
    float angle = 0;
    float palmRadius = 0;
    float palmTangent = 0;
    float pressDepth = 0;
    float headTurn = 0;
    float headDip = 0;
    float forwardReach = 0;
    float mouseReach = 0;
};

// ---------------------------------------------------------------------------
// Workstation + scene entry points
// ---------------------------------------------------------------------------
struct Workstation {
    // TS ReadonlyMap<KeyPlacement, number>; vector preserves TS iteration order.
    std::vector<std::pair<const KeyPlacement *, float>> pressDepths;
    MousePosition mouse;
    MouseButtonDepths mouseButtons;
    bool devicesFacePet = false;
    KeyboardLayout keyboardLayout = defaultKeyboardLayout;
};

void drawWorkstation(Canvas2D &ctx, const Workstation &workstation, Character character,
                     float opacity = 1);

// TS drawBearScene without chair / deskIdle / characterOnly (see header notes).
// leftMotion/rightMotion may be null; sweat may be null; gazeOffset may be null.
HeadHitArea drawBearScene(Canvas2D &ctx, const PawMotion *leftMotion, const PawMotion *rightMotion,
                          const Workstation &workstation, Character character, Facing facing,
                          const HeadRubMotion &rub, const SweatMotion *sweat,
                          float workstationOpacity = 1, const Point *gazeOffset = nullptr,
                          float typingLean = 0);