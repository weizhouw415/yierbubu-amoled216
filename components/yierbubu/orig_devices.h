#pragma once
// orig_devices.h — C++17 port of the MIT-licensed RedIce007/YIERBUBU desktop-pet
// renderer (https://github.com/RedIce007/YIERBUBU), device subset:
//   src/drawUtils.ts     (easing / bell / plateau / oval / clipAboveKeyboard /
//                         drawChubbyBearArm; clamp/mix/smoothStep already live
//                         in canvas2d.h as c2d_clamp / c2d_mix / c2d_smoothStep)
//   src/keyboard.ts      (layouts 87/98/104/108, key geometry, keycap drawing)
//   src/keyProjection.ts (floating keycap + light-cone press projections)
//   src/mouse.ts         (mouse body, button press depths, click ripple effects)
//
// Approximations vs. the TypeScript original (Canvas2D here has no text, no
// drawImage/offscreen canvas and no shadowBlur):
//  * Key labels (ctx.fillText) and the LMB/RMB/MMB badge texts are DROPPED —
//    the firmware renderer has no font rasterizer. keyFontSize() is kept for
//    auditability. All geometry/colors are otherwise exact.
//  * createKeycapProjection() does not rasterize an offscreen canvas; it returns
//    the same center/width/height/light metadata and drawProjectedKeycap()
//    re-renders the keycap vector shapes directly (same transform chain).
//    The TS ceil(width*4)/ceil(height*4) pixel aspect ratio is replaced by the
//    exact float width/height ratio (sub-pixel difference).
//  * ctx.shadowBlur glows (projection cones blur 5, caps blur 2, badge blur 6)
//    are SKIPPED; the badge keeps its solid "side" lip which carries most of
//    the depth cue.
//  * Keycap face "gradients": the TS already uses flat fills (side wall darker,
//    top face lighter) — ported verbatim, geometry exact.
//  * Canvas2D::restore() does not restore clip masks, so drawMouse() calls
//    clearClip() after its internal body clip. Do not call drawMouse() inside
//    an outer clip you need preserved (re-apply it afterwards).
//
// TS Map iteration order == layout row/key order; preserved via std::vector.
// All constants copied verbatim from the TS sources. Float math, no exceptions,
// no RTTI; layout tables are built once into function-local statics (no
// per-frame heap churn).

#include "canvas2d.h"
#include <stdint.h>
#include <string>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// scene (bearScene.ts: 600x500 scene coordinate space)
// ---------------------------------------------------------------------------
constexpr float sceneWidth = 600.0f;
constexpr float sceneHeight = 500.0f;

struct C2DPoint {
    float x = 0, y = 0;
};

// TS uses the Chinese strings '一二' / '布布' as palette keys.
enum class Character : uint8_t { YIER = 0, BUBU = 1 };

// ---------------------------------------------------------------------------
// drawUtils.ts (clamp/mix/smoothStep are c2d_clamp/c2d_mix/c2d_smoothStep)
// ---------------------------------------------------------------------------
float easeOutCubic(float value);
float easeInCubic(float value);
float easeInOutCubic(float value);
float easeOutBack(float value, float overshoot = 1.70158f);
float bell(float progress, float start, float peak, float end);
float plateau(float progress, float inStart, float inEnd, float outStart, float outEnd);
void oval(Canvas2D &ctx, float x, float y, float radiusX, float radiusY,
          const C2DColor &fill, float tilt = 0);
// Clips away everything below the keyboard back edge perspective line.
// NOTE: caller must clearClip() when done (Canvas2D::restore keeps clip masks).
void clipAboveKeyboard(Canvas2D &ctx, float extraY = 0);
void drawChubbyBearArm(Canvas2D &ctx, const C2DColor &fur, float shX, float shY,
                       float palmX, float palmY, float radius, float bowX, float bowY,
                       const C2DColor &ink = C2DColor::hex("#48241c"));

// ---------------------------------------------------------------------------
// keyboard.ts
// ---------------------------------------------------------------------------
enum class KeyboardLayout : int { K87 = 87, K98 = 98, K104 = 104, K108 = 108 };
constexpr KeyboardLayout defaultKeyboardLayout = KeyboardLayout::K87;
bool isKeyboardLayout(int value);

enum class KeyColor : uint8_t { Base, Primary, Secondary, Accent };
enum class Hand : uint8_t { Left, Right };
enum class Facing : uint8_t { Left, Center, Right };

struct KeySpec {
    std::string label;
    std::string code;
    float units = 1;
    float heightUnits = 1;
    KeyColor fill = KeyColor::Base;
};

struct KeyPosition {
    float x = 0, y = 0;
    Hand hand = Hand::Left;
    Facing facing = Facing::Center;
};

struct KeyPlacement {
    std::string label;
    std::string code;
    KeyColor fill = KeyColor::Base;
    float width = 0, height = 0;
    KeyPosition normal;
    KeyPosition reversed;
};

struct KeyFill {
    C2DColor released, pressed;
};

struct Palette {
    C2DColor ink, frame, deck, side;
    KeyFill base, primary, secondary, accent;
};

const Palette &paletteFor(Character character);
const KeyFill &keyFillFor(const Palette &palette, KeyColor color);

// Fixed reference frame (does not shift when the layout changes).
const C2DMat &referenceProjection();
float keyboardCenterX();
float keyboardDepthAngle();
C2DPoint referenceKeyPoint(float pressDepth);

const KeyPlacement *keyForCode(const char *code,
                               KeyboardLayout layout = defaultKeyboardLayout);
bool isMainTypingKey(const KeyPlacement &key);
float typingShiftFor(KeyboardLayout layout, bool devicesFacePet);
const KeyPosition &keyPosition(const KeyPlacement &key, bool devicesFacePet);
Hand keyHand(const KeyPlacement &key, bool devicesFacePet, bool expandedMousePaw);
const KeyPlacement *keyAtPoint(float x, float y, bool devicesFacePet,
                               KeyboardLayout layout = defaultKeyboardLayout);
C2DPoint keyPoint(const KeyPlacement &key, float pressDepth, bool devicesFacePet = false,
                  KeyboardLayout layout = defaultKeyboardLayout);
float keyFontSize(const KeyPlacement &key); // kept for auditability; text is not rendered

// TS drawKeycap (internal): side wall stays put, top face sinks by capDepth*depth.
void drawKeycap(Canvas2D &ctx, const KeyPlacement &key, const KeyPosition &position,
                const Palette &palette, float depth, bool devicesFacePet);

// TS createKeycapProjection: metadata only (no offscreen canvas on device).
struct KeycapProjection {
    const KeyPlacement *key = nullptr;
    C2DPoint center;
    float width = 0, height = 0; // scene-unit bounding box incl. 2px margin
    KeyFill light;               // palette.primary
    Character character = Character::YIER;
    bool devicesFacePet = false;
    KeyboardLayout layout = defaultKeyboardLayout;
};
KeycapProjection createKeycapProjection(const KeyPlacement &key, Character character,
                                        bool devicesFacePet,
                                        KeyboardLayout layout = defaultKeyboardLayout);
// drawImage(cap.canvas, ...) equivalent: re-render the cap vector art scaled by
// `scale`, bbox centered at (cap.center.x, cap.center.y - lift). Caller sets alpha.
void drawProjectedKeycap(Canvas2D &ctx, const KeycapProjection &cap, float scale, float lift);

void drawKeyboard(Canvas2D &ctx,
                  const std::vector<std::pair<const KeyPlacement *, float>> &pressDepths,
                  Character character, bool devicesFacePet,
                  KeyboardLayout layout = defaultKeyboardLayout);

// ---------------------------------------------------------------------------
// keyProjection.ts (canvas variant; the DOM/CSS variant is not ported)
// ---------------------------------------------------------------------------
constexpr int maxKeyProjections = 6; // TS maxProjections

struct CanvasKeyProjection {
    const KeyPlacement *key = nullptr;
    KeycapProjection cap;
    C2DColor beam;
    C2DColor shadow;
    float startedAt = 0; // ms; `now` is passed in instead of performance.now()
};

void clearCanvasKeyProjections(std::vector<CanvasKeyProjection> &projections);
void addCanvasKeyProjection(std::vector<CanvasKeyProjection> &projections,
                            const KeyPlacement &key, Character character,
                            bool devicesFacePet, KeyboardLayout keyboardLayout, float now);
// 890ms float + light-cone animation; expires finished entries from the front.
void drawCanvasKeyProjections(Canvas2D &ctx, std::vector<CanvasKeyProjection> &projections,
                              float now);

// ---------------------------------------------------------------------------
// mouse.ts
// ---------------------------------------------------------------------------
struct MousePosition {
    float x = 0, y = 0;
};

enum class MouseButton : uint8_t { Left, Right, Middle };

struct MouseButtonDepths {
    float left = 0, right = 0, middle = 0;
};
constexpr MouseButtonDepths emptyMouseButtonDepths{};

struct MouseClickEffect {
    MouseButton button = MouseButton::Left;
    float x = 0, y = 0;
    float startedAt = 0;
    float driftX = 0;
};

constexpr int mouseClickEffectDurationMs = 600;
constexpr int maxMouseClickEffects = 8;

extern const MousePosition mouseHome; // { x: 86, y: 395 }
MousePosition mouseHomeFor(KeyboardLayout layout = defaultKeyboardLayout);

MousePosition mouseGripPoint(MousePosition position, bool devicesFacePet = false,
                             const MouseButtonDepths &pressed = emptyMouseButtonDepths);
void addMouseClickEffect(std::vector<MouseClickEffect> &effects, MouseButton button,
                         MousePosition position, bool devicesFacePet, float now);

// TS drawMouse (body only).
void drawMouse(Canvas2D &ctx, MousePosition position, bool pink, bool devicesFacePet,
               const MouseButtonDepths &pressed = emptyMouseButtonDepths);
// TS drawMouseClickEffects (ripples + sparks + floating badges; badge text dropped).
void drawMouseClickEffects(Canvas2D &ctx, std::vector<MouseClickEffect> &effects, bool pink,
                           float now, float sceneW = sceneWidth);
// Convenience overload matching the firmware call signature: body + effects.
void drawMouse(Canvas2D &ctx, MousePosition position, bool pink, bool devicesFacePet,
               const MouseButtonDepths &pressed, std::vector<MouseClickEffect> &effects,
               float now, float sceneW = sceneWidth);
