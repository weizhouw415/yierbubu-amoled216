// orig_devices.cpp — C++17 port of the MIT-licensed RedIce007/YIERBUBU
// desktop-pet renderer, device subset. Sources (read-only reference):
//   /tmp/yierbubu-src/src/drawUtils.ts
//   /tmp/yierbubu-src/src/keyboard.ts
//   /tmp/yierbubu-src/src/keyProjection.ts
//   /tmp/yierbubu-src/src/mouse.ts
// See orig_devices.h for the list of deliberate approximations (no text, no
// offscreen canvas, no shadowBlur). All numeric constants are verbatim from TS.

#include "orig_devices.h"
#include <algorithm>
#include <math.h>
#include <string.h>

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

// ---------------------------------------------------------------------------
// drawUtils.ts
// ---------------------------------------------------------------------------

// ctx.arc(cx, cy, r, a0, a1, anticlockwise) continuation helper: unlike
// Canvas2D::ellipse() it does NOT moveTo, so the current subpath stays joined
// (used by drawChubbyBearArm). Sweep direction follows the sign of (a1 - a0).
void arcContinue(Canvas2D &ctx, float cx, float cy, float r, float a0, float a1) {
    const int N = 20;
    for (int i = 0; i <= N; i++) {
        float t = a0 + (a1 - a0) * i / N;
        ctx.lineTo(cx + cosf(t) * r, cy + sinf(t) * r);
    }
}

// ctx.roundRect(x, y, w, h, r) — circular corners via the standard kappa bezier.
void roundedRectPath(Canvas2D &ctx, float x, float y, float w, float h, float r) {
    r = std::min(r, std::min(w, h) * 0.5f);
    const float k = 0.5522847498f;
    const float rk = r * k;
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.lineTo(x + w - r, y);
    ctx.bezierCurveTo(x + w - r + rk, y, x + w, y + r - rk, x + w, y + r);
    ctx.lineTo(x + w, y + h - r);
    ctx.bezierCurveTo(x + w, y + h - r + rk, x + w - r + rk, y + h, x + w - r, y + h);
    ctx.lineTo(x + r, y + h);
    ctx.bezierCurveTo(x + r - rk, y + h, x, y + h - r + rk, x, y + h - r);
    ctx.lineTo(x, y + r);
    ctx.bezierCurveTo(x, y + r - rk, x + r - rk, y, x + r, y);
    ctx.closePath();
}

// keyboard.ts roundedBox(): fill + stroke with the current ink strokeStyle.
void roundedBox(Canvas2D &ctx, float x, float y, float width, float height, float radius,
                const C2DColor &fill, const C2DColor &ink, float lineWidth) {
    roundedRectPath(ctx, x, y, width, height, radius);
    ctx.fill(fill);
    ctx.stroke(ink, lineWidth);
}

// ---------------------------------------------------------------------------
// keyboard.ts — palettes
// ---------------------------------------------------------------------------

const KeyFill secondaryHighlight{C2DColor::hex("#b7dfdf"), C2DColor::hex("#87cacb")};

Palette makePalette(Character character) {
    Palette p;
    if (character == Character::YIER) { // '一二'
        p.ink = C2DColor::hex("#58342c");
        p.frame = C2DColor::hex("#edc584");
        p.deck = C2DColor::hex("#f7e7da");
        p.side = C2DColor::hex("#e7d7ca");
        p.base = {C2DColor::hex("#fffdf6"), C2DColor::hex("#e0d1c4")};
        p.primary = {C2DColor::hex("#efb1c0"), C2DColor::hex("#de93a6")};
        p.secondary = secondaryHighlight;
        p.accent = {C2DColor::hex("#f2cc9a"), C2DColor::hex("#e5b57f")};
    } else { // '布布'
        p.ink = C2DColor::hex("#343434");
        p.frame = C2DColor::hex("#929292");
        p.deck = C2DColor::hex("#cccccc");
        p.side = C2DColor::hex("#ababab");
        p.base = {C2DColor::hex("#eeeeee"), C2DColor::hex("#cccccc")};
        p.primary = {C2DColor::hex("#feca8c"), C2DColor::hex("#e3ad70")};
        p.secondary = secondaryHighlight;
        p.accent = {C2DColor::hex("#fff0ae"), C2DColor::hex("#eacb79")};
    }
    return p;
}

// ---------------------------------------------------------------------------
// keyboard.ts — layout data (ported exactly)
// ---------------------------------------------------------------------------

constexpr float unitWidth = 30;
constexpr float keyGap = 3;
constexpr float rowPitch = 25;
constexpr float fRowGap = 5;
constexpr float padding = 8;
constexpr float keyHeight = 20;
constexpr float capDepth = 4;
const C2DMat skewMatrix{1, 0.047f, -0.22f, 0.78f, 0, 0};
constexpr float referenceDeckWidth = 15 * unitWidth - keyGap + padding * 2;
constexpr float referenceDeckHeight = 4 * rowPitch + keyHeight + capDepth + padding * 2;

constexpr float mainBlockUnits = 15;
constexpr float normalLeftSplitU[6] = {7.1f, 7.0f, 6.5f, 6.75f, 7.25f, 10.0f};
constexpr float typingHomeCenterU = 6.75f;

struct RowItem {
    KeySpec key;
    float gap = 0;
    bool isGap = false;
    RowItem() = default;
    RowItem(KeySpec k) : key(std::move(k)) {} // NOLINT: implicit, mirrors TS union
    static RowItem Gap(float g) {
        RowItem r;
        r.isGap = true;
        r.gap = g;
        return r;
    }
};
using Row = std::vector<RowItem>;

Row operator+(Row a, const Row &b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
Row gapRow(float g) { return Row{RowItem::Gap(g)}; }

KeySpec KS(std::string label, std::string code, float units = 1,
           KeyColor fill = KeyColor::Base, float heightUnits = 1) {
    KeySpec k;
    k.label = std::move(label);
    k.code = std::move(code);
    k.units = units;
    k.heightUnits = heightUnits;
    k.fill = fill;
    return k;
}

// TS keys(labels): punctuation map, DigitN for digits, KeyX otherwise.
// All inputs here are ASCII, so one byte == one code point (TS [...labels]).
Row keys(const char *labels) {
    static const struct {
        const char *label;
        const char *code;
    } punctuationCodes[] = {
        {"`", "Backquote"}, {"-", "Minus"}, {"=", "Equal"},
        {"[", "BracketLeft"}, {"]", "BracketRight"}, {";", "Semicolon"},
        {"'", "Quote"}, {",", "Comma"}, {".", "Period"}, {"/", "Slash"},
    };
    Row out;
    for (const char *p = labels; *p; ++p) {
        std::string label(1, *p);
        std::string code;
        for (const auto &e : punctuationCodes) {
            if (label == e.label) {
                code = e.code;
                break;
            }
        }
        if (code.empty()) {
            if (*p >= '0' && *p <= '9') code = "Digit" + label;
            else code = "Key" + label;
        }
        out.push_back(KS(label, code));
    }
    return out;
}

Row fKeys(int start, int end) {
    Row out;
    for (int n = start; n <= end; n++) {
        std::string label = "F" + std::to_string(n);
        out.push_back(KS(label, label));
    }
    return out;
}

struct SharedRows {
    Row numberRowMain, qwertyRowMain, homeRowMain, stdFRowMain;
    Row stdNavRow0, stdNavRow1, stdNavRow2;
    Row stdShiftRowMain, stdBottomRowMain;
    Row numpadRow1, numpadRow2, numpadRow3, numpadRow4;
    Row mediaRow108;
    std::vector<Row> fullSizeLowerRows;
};

SharedRows buildSharedRows() {
    SharedRows r;
    r.numberRowMain = keys("`1234567890-=") + Row{KS("Backspace", "Backspace", 2)};
    r.qwertyRowMain = Row{KS("Tab", "Tab", 1.5f)} + Row{KS("Q", "KeyQ")} +
                      Row{KS("W", "KeyW", 1, KeyColor::Secondary)} + keys("ERTYUIOP[]") +
                      Row{KS("\\", "Backslash", 1.5f)};
    r.homeRowMain = Row{KS("Caps", "CapsLock", 1.75f)} +
                    Row{KS("A", "KeyA", 1, KeyColor::Secondary)} +
                    Row{KS("S", "KeyS", 1, KeyColor::Primary)} + keys("DF") +
                    Row{KS("G", "KeyG", 1, KeyColor::Accent)} + keys("HJKL;'") +
                    Row{KS("Enter", "Enter", 2.25f, KeyColor::Primary)};
    r.stdFRowMain = Row{KS("Esc", "Escape", 1, KeyColor::Primary)} + gapRow(1) +
                    fKeys(1, 4) + gapRow(0.5f) + fKeys(5, 8) + gapRow(0.5f) + fKeys(9, 12);
    r.stdNavRow0 = Row{KS("PrtSc", "PrintScreen"), KS("ScrLk", "ScrollLock"), KS("Pause", "Pause")};
    r.stdNavRow1 = Row{KS("Ins", "Insert"), KS("Home", "Home"), KS("PgUp", "PageUp")};
    r.stdNavRow2 = Row{KS("Del", "Delete"), KS("End", "End"), KS("PgDn", "PageDown")};
    r.stdShiftRowMain = Row{KS("Shift", "ShiftLeft", 2.25f, KeyColor::Primary)} +
                        keys("ZXCVBNM,./") + Row{KS("Shift", "ShiftRight", 2.75f)};
    r.stdBottomRowMain = Row{
        KS("Ctrl", "ControlLeft", 1.25f),
        KS("Win", "MetaLeft", 1.25f),
        KS("Alt", "AltLeft", 1.25f),
        KS("空格", "Space", 6.25f, KeyColor::Primary),
        KS("Alt", "AltRight", 1.25f),
        KS("Win", "MetaRight", 1.25f),
        KS("Menu", "ContextMenu", 1.25f),
        KS("Ctrl", "ControlRight", 1.25f),
    };
    r.numpadRow1 = Row{KS("Num", "NumLock"), KS("/", "NumpadDivide"),
                       KS("*", "NumpadMultiply"), KS("-", "NumpadSubtract")};
    r.numpadRow2 = Row{KS("7", "Numpad7"), KS("8", "Numpad8"), KS("9", "Numpad9"),
                       KS("+", "NumpadAdd", 1, KeyColor::Base, 2)};
    r.numpadRow3 = Row{KS("4", "Numpad4"), KS("5", "Numpad5"), KS("6", "Numpad6")};
    r.numpadRow4 = Row{KS("1", "Numpad1"), KS("2", "Numpad2"), KS("3", "Numpad3"),
                       KS("↵", "NumpadEnter", 1, KeyColor::Primary, 2)};
    r.mediaRow108 = Row{
        KS("Mute", "AudioVolumeMute", 1, KeyColor::Accent),
        KS("Vol-", "AudioVolumeDown", 1, KeyColor::Accent),
        KS("Vol+", "AudioVolumeUp", 1, KeyColor::Accent),
        KS("Calc", "LaunchApp2", 1, KeyColor::Accent),
    };
    r.fullSizeLowerRows = {
        r.numberRowMain + gapRow(0.25f) + r.stdNavRow1 + gapRow(0.25f) + r.numpadRow1,
        r.qwertyRowMain + gapRow(0.25f) + r.stdNavRow2 + gapRow(0.25f) + r.numpadRow2,
        r.homeRowMain + gapRow(3.5f) + r.numpadRow3,
        r.stdShiftRowMain + gapRow(1.25f) + Row{KS("↑", "ArrowUp", 1, KeyColor::Secondary)} +
            gapRow(1.25f) + r.numpadRow4,
        r.stdBottomRowMain + gapRow(0.25f) +
            Row{KS("←", "ArrowLeft", 1, KeyColor::Secondary),
                KS("↓", "ArrowDown", 1, KeyColor::Secondary),
                KS("→", "ArrowRight", 1, KeyColor::Secondary)} +
            gapRow(0.25f) + Row{KS("0", "Numpad0", 2), KS(".", "NumpadDecimal", 1)},
    };
    return r;
}
const SharedRows &sharedRows() {
    static const SharedRows r = buildSharedRows();
    return r;
}

struct LayoutSpec {
    float totalUnits;
    float scale;
    std::vector<Row> rows;
    std::vector<std::pair<std::string, std::string>> aliases;
};

std::vector<LayoutSpec> buildLayoutSpecs() {
    const SharedRows &s = sharedRows();
    std::vector<LayoutSpec> specs(4);
    // '87'
    specs[0].totalUnits = 18.25f;
    specs[0].scale = 0.73f;
    specs[0].rows = {
        s.stdFRowMain + gapRow(0.25f) + s.stdNavRow0,
        s.numberRowMain + gapRow(0.25f) + s.stdNavRow1,
        s.qwertyRowMain + gapRow(0.25f) + s.stdNavRow2,
        s.homeRowMain,
        s.stdShiftRowMain + gapRow(1.25f) + Row{KS("↑", "ArrowUp", 1, KeyColor::Secondary)},
        s.stdBottomRowMain + gapRow(0.25f) +
            Row{KS("←", "ArrowLeft", 1, KeyColor::Secondary),
                KS("↓", "ArrowDown", 1, KeyColor::Secondary),
                KS("→", "ArrowRight", 1, KeyColor::Secondary)},
    };
    specs[0].aliases = {{"Fn", "MetaRight"}, {"NumpadEnter", "Enter"}};
    // '98'
    specs[1].totalUnits = 19.5f;
    specs[1].scale = 0.70f;
    specs[1].rows = {
        Row{KS("Esc", "Escape", 1, KeyColor::Primary)} + gapRow(0.5f) +
            fKeys(1, 4) + gapRow(0.25f) + fKeys(5, 8) + gapRow(0.25f) + fKeys(9, 12) +
            gapRow(1.5f) +
            Row{KS("Del", "Delete"), KS("Home", "Home"), KS("PgUp", "PageUp"), KS("PgDn", "PageDown")},
        s.numberRowMain + gapRow(0.5f) + s.numpadRow1,
        s.qwertyRowMain + gapRow(0.5f) + s.numpadRow2,
        s.homeRowMain + gapRow(0.5f) + s.numpadRow3,
        Row{KS("Shift", "ShiftLeft", 2.25f, KeyColor::Primary)} + keys("ZXCVBNM,./") +
            Row{KS("Shift", "ShiftRight", 1.75f)} + gapRow(0.25f) +
            Row{KS("↑", "ArrowUp", 1, KeyColor::Secondary)} + gapRow(0.25f) + s.numpadRow4,
        Row{KS("Ctrl", "ControlLeft", 1.25f), KS("Win", "MetaLeft", 1.25f),
            KS("Alt", "AltLeft", 1.25f), KS("空格", "Space", 6.25f, KeyColor::Primary),
            KS("Alt", "AltRight", 1), KS("Fn", "Fn", 1), KS("Ctrl", "ControlRight", 1)} +
            gapRow(0.25f) +
            Row{KS("←", "ArrowLeft", 1, KeyColor::Secondary),
                KS("↓", "ArrowDown", 1, KeyColor::Secondary),
                KS("→", "ArrowRight", 1, KeyColor::Secondary)} +
            gapRow(0.25f) + Row{KS("0", "Numpad0", 1), KS(".", "NumpadDecimal", 1)},
    };
    specs[1].aliases = {{"MetaRight", "Fn"}};
    // '104'
    specs[2].totalUnits = 22.5f;
    specs[2].scale = 0.64f;
    specs[2].rows = {s.stdFRowMain + gapRow(0.25f) + s.stdNavRow0};
    specs[2].rows.insert(specs[2].rows.end(), s.fullSizeLowerRows.begin(), s.fullSizeLowerRows.end());
    specs[2].aliases = {{"Fn", "MetaRight"}};
    // '108'
    specs[3].totalUnits = 22.5f;
    specs[3].scale = 0.64f;
    specs[3].rows = {s.stdFRowMain + gapRow(0.25f) + s.stdNavRow0 + gapRow(0.25f) + s.mediaRow108};
    specs[3].rows.insert(specs[3].rows.end(), s.fullSizeLowerRows.begin(), s.fullSizeLowerRows.end());
    specs[3].aliases = {{"Fn", "MetaRight"},
                        {"VolumeMute", "AudioVolumeMute"},
                        {"VolumeDown", "AudioVolumeDown"},
                        {"VolumeUp", "AudioVolumeUp"},
                        {"LaunchCalculator", "LaunchApp2"}};
    return specs;
}

// ---------------------------------------------------------------------------
// keyboard.ts — reference frame & built layouts
// ---------------------------------------------------------------------------

struct ReferenceFrame {
    C2DMat projection;
    float centerX;
    float depthAngle;
};
const ReferenceFrame &refFrame() {
    static const ReferenceFrame f = [] {
        ReferenceFrame r;
        r.projection = C2DMat{}
                           .translated(328, 350)
                           .scaled(0.8f, 0.8f)
                           .multiply(skewMatrix)
                           .translated(-referenceDeckWidth / 2, 0);
        float cx, cy;
        r.projection.transformPoint(referenceDeckWidth / 2, referenceDeckHeight / 2, cx, cy);
        r.centerX = cx;
        r.depthAngle = atan2f(-r.projection.c, r.projection.d);
        return r;
    }();
    return f;
}

Facing facingAt(float screenX) {
    const float centerX = refFrame().centerX;
    if (screenX < centerX - 65) return Facing::Left;
    if (screenX < centerX + 65) return Facing::Center;
    return Facing::Right;
}

struct BuiltLayout {
    float deckWidth = 0, deckHeight = 0;
    C2DMat projection, sceneToKeyboard;
    std::vector<KeyPlacement> positions; // TS Map/positions order preserved
    std::vector<std::pair<std::string, const KeyPlacement *>> keysByCode;
};

BuiltLayout buildLayout(const LayoutSpec &spec) {
    BuiltLayout L;
    L.deckWidth = spec.totalUnits * unitWidth - keyGap + padding * 2;
    const int rowCount = (int)spec.rows.size();
    L.deckHeight = (rowCount - 1) * rowPitch + fRowGap + keyHeight + capDepth + padding * 2;
    const float anchorX = refFrame().centerX - spec.scale * skewMatrix.c * (L.deckHeight / 2);
    const float anchorY = 350 + (anchorX - 328) * 0.047f;
    L.projection = C2DMat{}
                       .translated(anchorX, anchorY)
                       .scaled(spec.scale, spec.scale)
                       .multiply(skewMatrix)
                       .translated(-L.deckWidth / 2, 0);
    L.sceneToKeyboard = L.projection.inverse();

    for (int rowIndex = 0; rowIndex < rowCount; rowIndex++) {
        const Row &row = spec.rows[rowIndex];
        float cursorU = 0;
        const float rowY = padding + rowIndex * rowPitch + (rowIndex > 0 ? fRowGap : 0);
        for (const RowItem &item : row) {
            if (item.isGap) {
                cursorU += item.gap;
                continue;
            }
            const KeySpec &key = item.key;
            const float startX = padding + cursorU * unitWidth;
            const float cellWidth = key.units * unitWidth;
            const float width = cellWidth - keyGap;
            const float height = (key.heightUnits - 1) * rowPitch + keyHeight;
            const float centerU = cursorU + key.units / 2;
            float normalScreenX, tmpY;
            L.projection.transformPoint(startX + width / 2, rowY + height / 2, normalScreenX, tmpY);
            const float reversedX = L.deckWidth - startX - width;
            const float reversedY = L.deckHeight - rowY - height - capDepth;
            float reversedScreenX;
            L.projection.transformPoint(reversedX + width / 2, reversedY + height / 2,
                                        reversedScreenX, tmpY);
            KeyPlacement p;
            p.label = key.label;
            p.code = key.code;
            p.fill = key.fill;
            p.width = width;
            p.height = height;
            p.normal = {startX, rowY,
                        centerU < normalLeftSplitU[rowIndex] ? Hand::Left : Hand::Right,
                        facingAt(normalScreenX)};
            p.reversed = {reversedX, reversedY,
                          key.code == "Space" ? Hand::Right
                          : reversedScreenX < refFrame().centerX + 8 ? Hand::Left : Hand::Right,
                          facingAt(reversedScreenX)};
            L.positions.push_back(std::move(p));
            cursorU += key.units;
        }
    }
    for (const KeyPlacement &k : L.positions) L.keysByCode.emplace_back(k.code, &k);
    for (const auto &alias : spec.aliases) {
        for (const auto &entry : L.keysByCode) {
            if (entry.first == alias.second) {
                L.keysByCode.emplace_back(alias.first, entry.second);
                break;
            }
        }
    }
    return L;
}

int layoutIndex(KeyboardLayout layout) {
    switch (layout) {
        case KeyboardLayout::K87: return 0;
        case KeyboardLayout::K98: return 1;
        case KeyboardLayout::K104: return 2;
        case KeyboardLayout::K108: return 3;
    }
    return 0;
}

const std::vector<LayoutSpec> &layoutSpecs() {
    static const std::vector<LayoutSpec> specs = buildLayoutSpecs();
    return specs;
}

const BuiltLayout &layoutFor(KeyboardLayout layout) {
    static const std::vector<BuiltLayout> layouts = [] {
        std::vector<BuiltLayout> v;
        for (const LayoutSpec &spec : layoutSpecs()) v.push_back(buildLayout(spec));
        return v;
    }();
    return layouts[layoutIndex(layout)];
}

// UTF-16 length of the label (TS key.label.length); all labels are BMP, so
// this equals the Unicode code-point count.
int labelLength(const std::string &label) {
    int n = 0;
    for (size_t i = 0; i < label.size();) {
        unsigned char c = (unsigned char)label[i];
        i += (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;
        n++;
    }
    return n;
}

float pressDepthFor(const std::vector<std::pair<const KeyPlacement *, float>> &pressDepths,
                    const KeyPlacement *key) {
    for (const auto &entry : pressDepths)
        if (entry.first == key) return entry.second;
    return 0;
}

// ---------------------------------------------------------------------------
// keyProjection.ts helpers
// ---------------------------------------------------------------------------

float interpolate(float from, float to, float progress) { return from + (to - from) * progress; }

float fade(float progress, float peakAt, float peak) {
    return progress < peakAt ? peak * progress / peakAt : peak * (1 - progress) / (1 - peakAt);
}

// ---------------------------------------------------------------------------
// mouse.ts constants
// ---------------------------------------------------------------------------

const C2DColor mouseInk = C2DColor::hex("#58342c");

// Path2D body: M 0 -30 C -15 -30 -20 -20 -20 -6 L -20 9 C -20 23 -12 30 0 30
//              C 12 30 20 23 20 9 L 20 -6 C 20 -20 15 -30 0 -30 Z
void mouseBodyPath(Canvas2D &ctx) {
    ctx.beginPath();
    ctx.moveTo(0, -30);
    ctx.bezierCurveTo(-15, -30, -20, -20, -20, -6);
    ctx.lineTo(-20, 9);
    ctx.bezierCurveTo(-20, 23, -12, 30, 0, 30);
    ctx.bezierCurveTo(12, 30, 20, 23, 20, 9);
    ctx.lineTo(20, -6);
    ctx.bezierCurveTo(20, -20, 15, -30, 0, -30);
    ctx.closePath();
}
// Path2D buttons: M -19 -5 Q 0 -8 19 -5 M 0 -30 V -24 M 0 -12 V -7
void mouseButtonsPath(Canvas2D &ctx) {
    ctx.beginPath();
    ctx.moveTo(-19, -5);
    ctx.quadraticCurveTo(0, -8, 19, -5);
    ctx.moveTo(0, -30);
    ctx.lineTo(0, -24);
    ctx.moveTo(0, -12);
    ctx.lineTo(0, -7);
}
// leftButtonRegion: M -22 -32 L 0 -32 L 0 -6.5 Q -9.5 -6.5 -19 -5 L -22 -5 Z
void mouseLeftButtonRegion(Canvas2D &ctx) {
    ctx.beginPath();
    ctx.moveTo(-22, -32);
    ctx.lineTo(0, -32);
    ctx.lineTo(0, -6.5f);
    ctx.quadraticCurveTo(-9.5f, -6.5f, -19, -5);
    ctx.lineTo(-22, -5);
    ctx.closePath();
}
// rightButtonRegion: M 0 -32 L 22 -32 L 22 -5 L 19 -5 Q 9.5 -6.5 0 -6.5 Z
void mouseRightButtonRegion(Canvas2D &ctx) {
    ctx.beginPath();
    ctx.moveTo(0, -32);
    ctx.lineTo(22, -32);
    ctx.lineTo(22, -5);
    ctx.lineTo(19, -5);
    ctx.quadraticCurveTo(9.5f, -6.5f, 0, -6.5f);
    ctx.closePath();
}

const MousePosition restGripNormal{5.5f, 5.5f};
const MousePosition restGripReversed{-3.5f, 6.0f};

const MousePosition buttonVisualLocal[3] = {{-10, -17}, {10, -17}, {0, -18}}; // L, R, M
const MousePosition buttonPressLocal[3] = {{-15, -13}, {15, -13}, {0, -17}};  // L, R, M
constexpr float buttonNudgeWeight = 0.28f;

int buttonIndex(MouseButton b) {
    switch (b) {
        case MouseButton::Left: return 0;
        case MouseButton::Right: return 1;
        case MouseButton::Middle: return 2;
    }
    return 0;
}

struct ClickEffectStyle {
    C2DColor fill, side, ring, spark;
};
// clickEffectStyles[pink|teal][left|right|middle]
const ClickEffectStyle clickEffectStyles[2][3] = {
    {
        {C2DColor::hex("#ffd1df"), C2DColor::hex("#e79db3"), C2DColor::hex("#f28ca8"), C2DColor::hex("#ff9eb8")},
        {C2DColor::hex("#c8eceb"), C2DColor::hex("#8ec7c7"), C2DColor::hex("#79c2c3"), C2DColor::hex("#8fd5d6")},
        {C2DColor::hex("#fce3b4"), C2DColor::hex("#dfb574"), C2DColor::hex("#e8b363"), C2DColor::hex("#f2c47d")},
    },
    {
        {C2DColor::hex("#ffe0b3"), C2DColor::hex("#dda96b"), C2DColor::hex("#e8a85c"), C2DColor::hex("#f6bc76")},
        {C2DColor::hex("#c8eceb"), C2DColor::hex("#8ec7c7"), C2DColor::hex("#79c2c3"), C2DColor::hex("#8fd5d6")},
        {C2DColor::hex("#fff1b3"), C2DColor::hex("#dec46b"), C2DColor::hex("#e0c05a"), C2DColor::hex("#efd271")},
    },
};

float mouseAngle(bool devicesFacePet) {
    return devicesFacePet ? kPi + keyboardDepthAngle() : 0.12f;
}

MousePosition mouseLocalToScene(MousePosition position, float localX, float localY,
                                bool devicesFacePet) {
    const float angle = mouseAngle(devicesFacePet);
    const float cs = cosf(angle), sn = sinf(angle);
    return {position.x + localX * cs - localY * sn, position.y + localX * sn + localY * cs};
}

MousePosition mouseButtonPoint(MousePosition position, MouseButton button, bool devicesFacePet) {
    const MousePosition &local = buttonVisualLocal[buttonIndex(button)];
    return mouseLocalToScene(position, local.x, local.y, devicesFacePet);
}

float signf(float v) { return (v > 0) - (v < 0); }

} // namespace

// ---------------------------------------------------------------------------
// drawUtils.ts — public
// ---------------------------------------------------------------------------

float easeOutCubic(float value) {
    float t = 1 - c2d_clamp(value, 0, 1);
    return 1 - t * t * t;
}
float easeInCubic(float value) {
    float t = c2d_clamp(value, 0, 1);
    return t * t * t;
}
float easeInOutCubic(float value) {
    const float t = c2d_clamp(value, 0, 1);
    if (t < 0.5f) return 4 * t * t * t;
    float u = -2 * t + 2;
    return 1 - u * u * u / 2;
}
float easeOutBack(float value, float overshoot) {
    const float t = c2d_clamp(value, 0, 1) - 1;
    return 1 + t * t * ((overshoot + 1) * t + overshoot);
}
float bell(float progress, float start, float peak, float end) {
    if (progress <= start || progress >= end) return 0;
    return progress < peak ? c2d_smoothStep((progress - start) / (peak - start))
                           : 1 - c2d_smoothStep((progress - peak) / (end - peak));
}
float plateau(float progress, float inStart, float inEnd, float outStart, float outEnd) {
    if (progress <= inStart || progress >= outEnd) return 0;
    if (progress < inEnd) return c2d_smoothStep((progress - inStart) / (inEnd - inStart));
    if (progress <= outStart) return 1;
    return 1 - c2d_smoothStep((progress - outStart) / (outEnd - outStart));
}
void oval(Canvas2D &ctx, float x, float y, float radiusX, float radiusY, const C2DColor &fill,
          float tilt) {
    ctx.beginPath();
    ctx.ellipse(x, y, radiusX, radiusY, tilt, 0, kTwoPi);
    ctx.fill(fill);
}
void clipAboveKeyboard(Canvas2D &ctx, float extraY) {
    auto yAt = [&](float x) { return 350 + (x - 328) * 0.047f + extraY; };
    ctx.beginPath();
    ctx.moveTo(0, 0);
    ctx.lineTo(600, 0);
    ctx.lineTo(600, yAt(600));
    ctx.lineTo(0, yAt(0));
    ctx.closePath();
    ctx.clip();
}
void drawChubbyBearArm(Canvas2D &ctx, const C2DColor &fur, float shX, float shY, float palmX,
                       float palmY, float radius, float bowX, float bowY, const C2DColor &ink) {
    const float dx = palmX - shX;
    const float dy = palmY - shY;
    const float len = std::max(0.001f, hypotf(dx, dy));
    const float ux = dx / len;
    const float uy = dy / len;
    const float nx = -uy;
    const float ny = ux;
    const float rootR = radius + 1.2f;

    const float s1x = shX + nx * rootR;
    const float s1y = shY + ny * rootR;
    const float s2x = shX - nx * rootR;
    const float s2y = shY - ny * rootR;
    const float p1x = palmX + nx * radius;
    const float p1y = palmY + ny * radius;
    const float p2x = palmX - nx * radius;
    const float p2y = palmY - ny * radius;

    const float midX = (shX + palmX) * 0.5f + bowX;
    const float midY = (shY + palmY) * 0.5f + bowY;
    const float c1x = midX + nx * (radius + 0.5f);
    const float c1y = midY + ny * (radius + 0.5f);
    const float c2x = midX - nx * (radius + 0.5f);
    const float c2y = midY - ny * (radius + 0.5f);

    const float a1 = atan2f(p1y - palmY, p1x - palmX);
    const float a2 = atan2f(p2y - palmY, p2x - palmX);
    // TS ctx.arc(..., a1, a2, true): anticlockwise half-circle from a1 to a2.
    float aEnd = a2;
    if (aEnd > a1) aEnd -= kTwoPi;

    auto traceArm = [&] {
        ctx.beginPath();
        ctx.moveTo(s1x, s1y);
        ctx.quadraticCurveTo(c1x, c1y, p1x, p1y);
        arcContinue(ctx, palmX, palmY, radius, a1, aEnd);
        ctx.quadraticCurveTo(c2x, c2y, s2x, s2y);
    };

    traceArm();
    ctx.closePath();
    ctx.fill(fur);

    traceArm();
    ctx.stroke(ink, 3.5f); // round cap/join are Canvas2D defaults
}

// ---------------------------------------------------------------------------
// keyboard.ts — public
// ---------------------------------------------------------------------------

bool isKeyboardLayout(int value) {
    return value == 87 || value == 98 || value == 104 || value == 108;
}

const Palette &paletteFor(Character character) {
    static const Palette palettes[2] = {makePalette(Character::YIER), makePalette(Character::BUBU)};
    return palettes[character == Character::YIER ? 0 : 1];
}

const KeyFill &keyFillFor(const Palette &palette, KeyColor color) {
    switch (color) {
        case KeyColor::Primary: return palette.primary;
        case KeyColor::Secondary: return palette.secondary;
        case KeyColor::Accent: return palette.accent;
        case KeyColor::Base: break;
    }
    return palette.base;
}

const C2DMat &referenceProjection() { return refFrame().projection; }
float keyboardCenterX() { return refFrame().centerX; }
float keyboardDepthAngle() { return refFrame().depthAngle; }

C2DPoint referenceKeyPoint(float pressDepth) {
    const float x = padding + 1.75f * unitWidth;
    const float y = padding + 2 * rowPitch;
    C2DPoint out;
    refFrame().projection.transformPoint(x + (unitWidth - keyGap) * 0.5f,
                                         y + keyHeight * 0.3f + capDepth * pressDepth, out.x, out.y);
    return out;
}

const KeyPlacement *keyForCode(const char *code, KeyboardLayout layout) {
    const BuiltLayout &L = layoutFor(layout);
    for (const auto &entry : L.keysByCode)
        if (entry.first == code) return entry.second;
    return nullptr;
}

bool isMainTypingKey(const KeyPlacement &key) {
    return key.normal.x + key.width / 2 < padding + mainBlockUnits * unitWidth;
}

float typingShiftFor(KeyboardLayout layout, bool devicesFacePet) {
    const LayoutSpec &spec = layoutSpecs()[layoutIndex(layout)];
    // (totalUnits/2 - typingHomeCenterU) * unitWidth * scale * 0.25, signed by facing.
    const float bearOffset = (spec.totalUnits / 2 - typingHomeCenterU) * unitWidth * spec.scale * 0.25f;
    return devicesFacePet ? bearOffset : -bearOffset;
}

const KeyPosition &keyPosition(const KeyPlacement &key, bool devicesFacePet) {
    return devicesFacePet ? key.reversed : key.normal;
}

Hand keyHand(const KeyPlacement &key, bool devicesFacePet, bool expandedMousePaw) {
    if (devicesFacePet && expandedMousePaw)
        return key.normal.hand == Hand::Left ? Hand::Right : Hand::Left;
    return keyPosition(key, devicesFacePet).hand;
}

const KeyPlacement *keyAtPoint(float x, float y, bool devicesFacePet, KeyboardLayout layout) {
    const BuiltLayout &L = layoutFor(layout);
    float px, py;
    L.sceneToKeyboard.transformPoint(x, y, px, py);
    for (const KeyPlacement &key : L.positions) {
        const KeyPosition &pos = keyPosition(key, devicesFacePet);
        if (px >= pos.x && px <= pos.x + key.width && py >= pos.y &&
            py <= pos.y + key.height + capDepth)
            return &key;
    }
    return nullptr;
}

C2DPoint keyPoint(const KeyPlacement &key, float pressDepth, bool devicesFacePet,
                  KeyboardLayout layout) {
    const KeyPosition &pos = keyPosition(key, devicesFacePet);
    // Space contact point follows the pressing paw's side.
    const float contact = key.code == "Space" ? (devicesFacePet ? 0.69f : 0.31f) : 0.5f;
    C2DPoint out;
    layoutFor(layout).projection.transformPoint(pos.x + key.width * contact,
                                                pos.y + key.height * 0.35f + capDepth * pressDepth,
                                                out.x, out.y);
    return out;
}

float keyFontSize(const KeyPlacement &key) {
    const int length = labelLength(key.label);
    if (length <= 1) return 12;
    if (key.width >= 34) return 9;
    if (length == 2) return 10;
    if (length == 3) return 8.5f;
    return 7;
}

void drawKeycap(Canvas2D &ctx, const KeyPlacement &key, const KeyPosition &position,
                const Palette &palette, float depth, bool devicesFacePet) {
    (void)devicesFacePet; // only affected the (dropped) rotated label text
    const float pressed = capDepth * depth;
    const float x = position.x, y = position.y;
    // Side wall stays fixed; the top face sinks with press depth.
    roundedBox(ctx, x, y + capDepth, key.width, key.height, 5, palette.side, palette.ink, 1.5f);
    const KeyFill &fill = keyFillFor(palette, key.fill);
    roundedBox(ctx, x, y + pressed, key.width, key.height, 5,
               pressed > 0 ? fill.pressed : fill.released, palette.ink, 1.7f);
    // TS fillText(key.label, ...) dropped: no font rasterizer in Canvas2D.
}

KeycapProjection createKeycapProjection(const KeyPlacement &key, Character character,
                                        bool devicesFacePet, KeyboardLayout layout) {
    const C2DMat &projection = layoutFor(layout).projection;
    const float depth = key.height + capDepth;
    const float margin = 2;
    KeycapProjection cap;
    cap.key = &key;
    cap.width = projection.a * key.width - projection.c * depth + 2 * margin;
    cap.height = projection.b * key.width + projection.d * depth + 2 * margin;
    cap.light = paletteFor(character).primary;
    cap.character = character;
    cap.devicesFacePet = devicesFacePet;
    cap.layout = layout;
    const KeyPosition &pos = keyPosition(key, devicesFacePet);
    projection.transformPoint(pos.x + key.width / 2, pos.y + key.height / 2 + 1,
                              cap.center.x, cap.center.y);
    return cap;
}

void drawProjectedKeycap(Canvas2D &ctx, const KeycapProjection &cap, float scale, float lift) {
    // Replicates the offscreen-canvas transform chain of createKeycapProjection
    // plus the drawImage placement, without an intermediate raster:
    //   canvas content (scene units) = translate(margin - c*depth, margin) * M * translate(-x,-y)
    //   drawImage bbox centered at (center.x, center.y - lift), size cap.width*scale.
    const KeyPlacement &key = *cap.key;
    const C2DMat &projection = layoutFor(cap.layout).projection;
    const float depth = key.height + capDepth;
    const float margin = 2;
    const KeyPosition &pos = keyPosition(key, cap.devicesFacePet);
    ctx.save();
    ctx.translate(cap.center.x, cap.center.y - lift);
    ctx.scale(scale, scale);
    ctx.translate(margin - projection.c * depth - cap.width / 2, margin - cap.height / 2);
    ctx.transform(projection.a, projection.b, projection.c, projection.d, 0, 0);
    ctx.translate(-pos.x, -pos.y);
    drawKeycap(ctx, key, pos, paletteFor(cap.character), 0, cap.devicesFacePet);
    ctx.restore();
}

void drawKeyboard(Canvas2D &ctx,
                  const std::vector<std::pair<const KeyPlacement *, float>> &pressDepths,
                  Character character, bool devicesFacePet, KeyboardLayout layout) {
    const BuiltLayout &L = layoutFor(layout);
    const Palette &palette = paletteFor(character);
    ctx.save();
    ctx.transform(L.projection.a, L.projection.b, L.projection.c, L.projection.d,
                  L.projection.e, L.projection.f);
    roundedBox(ctx, 0, 6, L.deckWidth, L.deckHeight, 15, palette.frame, palette.ink, 3.6f);
    roundedBox(ctx, 0, 0, L.deckWidth, L.deckHeight, 15, palette.deck, palette.ink, 3.2f);
    for (const KeyPlacement &key : L.positions) {
        drawKeycap(ctx, key, keyPosition(key, devicesFacePet), palette,
                   pressDepthFor(pressDepths, &key), devicesFacePet);
    }
    ctx.restore();
}

// ---------------------------------------------------------------------------
// keyProjection.ts — public
// ---------------------------------------------------------------------------

void clearCanvasKeyProjections(std::vector<CanvasKeyProjection> &projections) {
    projections.clear(); // no offscreen canvases to release
}

void addCanvasKeyProjection(std::vector<CanvasKeyProjection> &projections, const KeyPlacement &key,
                             Character character, bool devicesFacePet,
                             KeyboardLayout keyboardLayout, float now) {
    KeycapProjection cap = createKeycapProjection(key, character, devicesFacePet, keyboardLayout);
    if ((int)projections.size() >= maxKeyProjections) projections.erase(projections.begin());
    CanvasKeyProjection p;
    p.key = &key;
    p.beam = character == Character::YIER ? cap.light.released : C2DColor::hex("#fff");
    p.shadow = character == Character::YIER ? cap.light.pressed : C2DColor::hex("#adbac8");
    p.startedAt = now;
    p.cap = cap;
    projections.push_back(p);
}

void drawCanvasKeyProjections(Canvas2D &ctx, std::vector<CanvasKeyProjection> &projections,
                              float now) {
    const float duration = 890;
    while (!projections.empty() && now >= projections[0].startedAt + duration)
        projections.erase(projections.begin());

    // All light cones sit below the floating keycaps, as in the CSS version.
    for (const CanvasKeyProjection &p : projections) {
        const float age = std::max(0.0f, now - p.startedAt);
        const float progress = age / duration;
        const float opening = std::min(progress / 0.54f, 1.0f);
        const float width = sceneWidth * (0.078f + p.key->width * 0.00065f) *
                            interpolate(0.32f, 1.0f, opening);
        const float height = sceneWidth * 0.11f * interpolate(0.05f, 1.0f, opening);

        ctx.save();
        ctx.translate(p.cap.center.x, p.cap.center.y);
        ctx.setGlobalAlpha(fade(progress, 0.2f, 0.95f));
        // TS shadowColor/shadowBlur 5 glow: skipped (no shadow support).
        ctx.lightCone(width, height, width * 0.12f, p.beam);
        ctx.lightCone(width * 0.46f, height, width * 0.06f, C2DColor::hex("#fff"));
        if (age < 530) {
            ctx.setGlobalAlpha(0.95f * (1 - age / 530));
            ctx.beginPath();
            ctx.ellipse(0, 0, sceneWidth * 0.018f, sceneWidth * 0.0065f, 0, 0, kTwoPi);
            ctx.fill(p.beam);
        }
        ctx.restore();
    }

    for (const CanvasKeyProjection &p : projections) {
        const float progress = std::max(0.0f, (now - p.startedAt) / duration);
        const float movement = 1 - powf(1 - progress, 3);
        const float scale = interpolate(1.0f, p.key->code == "Space" ? 1.35f : 1.8f, movement);
        const float lift = sceneWidth * 0.1f * movement;
        ctx.save();
        ctx.setGlobalAlpha(fade(progress, 0.17f, 0.87f));
        // TS shadowBlur 2 glow: skipped (no shadow support).
        drawProjectedKeycap(ctx, p.cap, scale, lift);
        ctx.restore();
    }
}

// ---------------------------------------------------------------------------
// mouse.ts — public
// ---------------------------------------------------------------------------

const MousePosition mouseHome{86, 395};

MousePosition mouseHomeFor(KeyboardLayout layout) {
    float x;
    switch (layout) {
        case KeyboardLayout::K87: x = 64; break;
        case KeyboardLayout::K98: x = 60; break;
        case KeyboardLayout::K104: x = 51; break;
        case KeyboardLayout::K108: x = 51; break;
        default: x = 64; break;
    }
    return {x, mouseHome.y};
}

MousePosition mouseGripPoint(MousePosition position, bool devicesFacePet,
                             const MouseButtonDepths &pressed) {
    const MousePosition &rest = devicesFacePet ? restGripReversed : restGripNormal;
    float localX = rest.x;
    float localY = rest.y;
    const float total = pressed.left + pressed.middle + pressed.right;
    if (total > 0) {
        const float targetX = (pressed.left * buttonPressLocal[0].x +
                               pressed.middle * buttonPressLocal[2].x +
                               pressed.right * buttonPressLocal[1].x) / total;
        const float targetY = (pressed.left * buttonPressLocal[0].y +
                               pressed.middle * buttonPressLocal[2].y +
                               pressed.right * buttonPressLocal[1].y) / total;
        const float weight = std::min(1.0f, total) * buttonNudgeWeight;
        localX = c2d_mix(rest.x, targetX, weight);
        localY = c2d_mix(rest.y, targetY, weight);
    }
    return mouseLocalToScene(position, localX, localY, devicesFacePet);
}

void addMouseClickEffect(std::vector<MouseClickEffect> &effects, MouseButton button,
                         MousePosition position, bool devicesFacePet, float now) {
    const MousePosition origin = mouseButtonPoint(position, button, devicesFacePet);
    const float sideBias = button == MouseButton::Middle ? 0 : signf(origin.x - position.x) * 5;
    int recentSameButton = 0;
    for (const MouseClickEffect &e : effects)
        if (e.button == button && now - e.startedAt < 220) recentSameButton++;
    const float jitter = recentSameButton == 0 ? 0 : (recentSameButton % 2 == 1 ? -1 : 1) * 4;
    if ((int)effects.size() >= maxMouseClickEffects) effects.erase(effects.begin());
    effects.push_back({button, origin.x, origin.y, now, sideBias + jitter});
}

void drawMouse(Canvas2D &ctx, MousePosition position, bool pink, bool devicesFacePet,
               const MouseButtonDepths &pressed) {
    ctx.save();
    ctx.translate(position.x, position.y);
    ctx.rotate(mouseAngle(devicesFacePet));

    // Reversed mouse: the bottom shell still offsets toward the screen bottom.
    const float sideOffset = devicesFacePet ? -3.0f : 3.0f;
    ctx.translate(0, sideOffset);
    mouseBodyPath(ctx);
    ctx.fill(C2DColor::hex(pink ? "#dc8ea4" : "#a5c9c8"));
    ctx.stroke(mouseInk, 2.8f);
    ctx.translate(0, -sideOffset);
    mouseBodyPath(ctx);
    ctx.fill(C2DColor::hex(pink ? "#ffc6d5" : "#cde5e3"));

    if (pressed.left > 0.01f || pressed.right > 0.01f) {
        ctx.save();
        mouseBodyPath(ctx);
        ctx.clip();
        const C2DColor highlight = C2DColor::hex(pink ? "#eb9eb4" : "#9cc3c2");
        const float baseAlpha = ctx.globalAlpha();
        if (pressed.left > 0.01f) {
            ctx.setGlobalAlpha(baseAlpha * c2d_clamp(pressed.left, 0, 1));
            mouseLeftButtonRegion(ctx);
            ctx.fill(highlight);
        }
        if (pressed.right > 0.01f) {
            ctx.setGlobalAlpha(baseAlpha * c2d_clamp(pressed.right, 0, 1));
            mouseRightButtonRegion(ctx);
            ctx.fill(highlight);
        }
        ctx.restore();
        // Canvas2D::restore() does not restore clip masks; undo the body clip.
        ctx.clearClip();
    }

    mouseBodyPath(ctx);
    ctx.stroke(mouseInk, 2.8f);

    mouseButtonsPath(ctx);
    ctx.stroke(mouseInk, 1.6f);
    const float wheelPress = c2d_clamp(pressed.middle, 0, 1);
    ctx.save();
    ctx.translate(0, -18);
    const float wheelScale = c2d_mix(1, 0.9f, wheelPress);
    ctx.scale(wheelScale, wheelScale);
    roundedRectPath(ctx, -3, -6, 6, 12, 3);
    ctx.fill(C2DColor::hex("#fffdf6"));
    if (wheelPress > 0.01f) {
        ctx.save();
        ctx.setGlobalAlpha(ctx.globalAlpha() * wheelPress);
        ctx.fill(C2DColor::hex(pink ? "#f29eb6" : "#f4c27d"));
        ctx.restore();
    }
    ctx.stroke(mouseInk, 1.6f);
    ctx.restore();
    ctx.restore();
}

void drawMouseClickEffects(Canvas2D &ctx, std::vector<MouseClickEffect> &effects, bool pink,
                           float now, float sceneW) {
    while (!effects.empty() && now >= effects[0].startedAt + mouseClickEffectDurationMs)
        effects.erase(effects.begin());
    if (effects.empty()) return;

    const ClickEffectStyle *palette = clickEffectStyles[pink ? 0 : 1];
    const C2DColor badgeInk = C2DColor::hex(pink ? "#58342c" : "#48241c");

    // Ripples and sparks first, floating badges on top (TS draw order).
    for (const MouseClickEffect &effect : effects) {
        const float age = std::max(0.0f, now - effect.startedAt);
        const float rippleDuration = 340;
        if (age >= rippleDuration) continue;
        const float t = age / rippleDuration;
        const float ease = 1 - powf(1 - t, 3);
        const ClickEffectStyle &style = palette[buttonIndex(effect.button)];

        ctx.save();
        ctx.translate(effect.x, effect.y);

        if (age < 170) {
            const float flash = 1 - age / 170;
            ctx.setGlobalAlpha(0.85f * flash);
            ctx.beginPath();
            ctx.ellipse(0, 0, c2d_mix(2.5f, 6.5f, 1 - flash), c2d_mix(2.5f, 6.5f, 1 - flash),
                        0, 0, kTwoPi);
            ctx.fill(C2DColor::hex("#fffdf6"));
        }

        ctx.setGlobalAlpha(0.92f * (1 - t));
        const float ringR = c2d_mix(4.5f, 21, ease);
        ctx.beginPath();
        ctx.ellipse(0, 0, ringR, ringR, 0, 0, kTwoPi);
        ctx.stroke(style.ring, c2d_mix(2.6f, 0.8f, ease));

        ctx.setGlobalAlpha(0.65f * (1 - t));
        const float innerRingR = c2d_mix(3, 13.5f, ease);
        ctx.beginPath();
        ctx.ellipse(0, 0, innerRingR, innerRingR, 0, 0, kTwoPi);
        ctx.stroke(C2DColor::hex("#fffdf6"), c2d_mix(1.5f, 0.6f, ease));

        // Four-way sparks.
        ctx.setGlobalAlpha(0.92f * (1 - t));
        const float sparkWidth = c2d_mix(2.1f, 0.8f, ease);
        const float inner = c2d_mix(6, 15, ease);
        const float outer = c2d_mix(10.5f, 23, ease);
        const float baseAngle = effect.button == MouseButton::Left ? -kPi * 0.72f
                              : effect.button == MouseButton::Right ? -kPi * 0.28f
                                                                    : -kPi * 0.5f;
        for (int index = 0; index < 4; index++) {
            const float angle = baseAngle + index * (kPi / 2);
            const float cs = cosf(angle), sn = sinf(angle);
            ctx.beginPath();
            ctx.moveTo(cs * inner, sn * inner);
            ctx.lineTo(cs * outer, sn * outer);
            ctx.stroke(style.spark, sparkWidth);
        }
        ctx.restore();
    }

    for (const MouseClickEffect &effect : effects) {
        const float age = std::max(0.0f, now - effect.startedAt);
        const float t = c2d_clamp(age / mouseClickEffectDurationMs, 0, 1);
        const ClickEffectStyle &style = palette[buttonIndex(effect.button)];
        const float alpha = t < 0.12f ? c2d_smoothStep(t / 0.12f)
                          : t < 0.6f ? 1.0f
                                     : 1 - c2d_smoothStep((t - 0.6f) / 0.4f);
        if (alpha <= 0.01f) continue;

        const float scale = t < 0.16f ? c2d_mix(0.72f, 1.09f, c2d_smoothStep(t / 0.16f))
                          : t < 0.34f ? c2d_mix(1.09f, 1.0f, c2d_smoothStep((t - 0.16f) / 0.18f))
                                      : c2d_mix(1.0f, 0.96f, (t - 0.34f) / 0.66f);
        const float rise = 32 * (1 - powf(1 - t, 2.4f));
        const float drift = effect.driftX * (1 - powf(1 - t, 2));
        const float badgeWidth = 36;
        const float badgeHeight = 18;
        const float badgeX = c2d_clamp(effect.x + drift, badgeWidth / 2 + 6,
                                       sceneW - badgeWidth / 2 - 6);
        const float badgeY = std::max(badgeHeight / 2 + 6, effect.y - 12 - rise);

        ctx.save();
        ctx.translate(badgeX, badgeY);
        ctx.scale(scale, scale);
        ctx.setGlobalAlpha(alpha);

        const float left = -badgeWidth / 2;
        const float top = -badgeHeight / 2;
        const float radius = 6;
        const float lip = 2.4f;

        // TS shadowBlur 6 / shadowOffsetY 1 glow: skipped; the solid side lip
        // below already carries the depth cue.
        roundedRectPath(ctx, left, top + lip, badgeWidth, badgeHeight, radius);
        ctx.fill(style.side);
        ctx.stroke(badgeInk, 1.6f);

        roundedRectPath(ctx, left, top, badgeWidth, badgeHeight, radius);
        ctx.fill(style.fill);
        ctx.stroke(badgeInk, 1.8f);

        ctx.beginPath();
        ctx.moveTo(left + 6, top + 2.6f);
        ctx.lineTo(left + badgeWidth - 6, top + 2.6f);
        ctx.stroke(C2DColor{255, 255, 255, 0.58f}, 1.2f);

        // TS fillText(buttonLabels[...]) dropped: no font rasterizer.
        ctx.restore();
    }
}

void drawMouse(Canvas2D &ctx, MousePosition position, bool pink, bool devicesFacePet,
               const MouseButtonDepths &pressed, std::vector<MouseClickEffect> &effects,
               float now, float sceneW) {
    drawMouse(ctx, position, pink, devicesFacePet, pressed);
    drawMouseClickEffects(ctx, effects, pink, now, sceneW);
}
