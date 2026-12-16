#pragma once
#include <stdint.h>

// The packed frame store begins after the original sprite blob.
static constexpr uint32_t FAST_FRAMES_OFFSET = 0;
static constexpr uint32_t FAST_FRAME_WIDTH = 480;
static constexpr uint32_t FAST_FRAME_HEIGHT = 480;
static constexpr uint32_t FAST_FRAME_BYTES = FAST_FRAME_WIDTH * FAST_FRAME_HEIGHT * 2;

// Canonical codes in the default 87-key layout. The generator and firmware use
// the same table so a Mac key or screen tap selects the same pose.
static constexpr const char *FAST_KEY_CODES[] = {
    "Escape", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "PrintScreen", "ScrollLock", "Pause", "Backquote", "Digit1", "Digit2", "Digit3", "Digit4",
    "Digit5", "Digit6", "Digit7", "Digit8", "Digit9", "Digit0", "Minus", "Equal", "Backspace",
    "Insert", "Home", "PageUp", "Tab", "KeyQ", "KeyW", "KeyE", "KeyR", "KeyT", "KeyY",
    "KeyU", "KeyI", "KeyO", "KeyP", "BracketLeft", "BracketRight", "Backslash", "Delete", "End", "PageDown",
    "CapsLock", "KeyA", "KeyS", "KeyD", "KeyF", "KeyG", "KeyH", "KeyJ", "KeyK", "KeyL",
    "Semicolon", "Quote", "Enter", "ShiftLeft", "KeyZ", "KeyX", "KeyC", "KeyV", "KeyB", "KeyN", "KeyM",
    "Comma", "Period", "Slash", "ShiftRight", "ArrowUp", "ControlLeft", "MetaLeft", "AltLeft", "Space",
    "AltRight", "MetaRight", "ContextMenu", "ControlRight", "ArrowLeft", "ArrowDown", "ArrowRight"
};
static constexpr uint32_t FAST_KEY_COUNT = sizeof(FAST_KEY_CODES) / sizeof(FAST_KEY_CODES[0]);
static constexpr uint32_t FAST_KEY_BASE = 1;
static constexpr uint32_t FAST_MOUSE_BASE = FAST_KEY_BASE + FAST_KEY_COUNT;
static constexpr uint32_t FAST_MOUSE_COUNT = 9; // 3x3 mouse positions
static constexpr uint32_t FAST_RUB_BASE = FAST_MOUSE_BASE + FAST_MOUSE_COUNT;
static constexpr uint32_t FAST_RUB_COUNT = 3;
static constexpr uint32_t FAST_SEQUENCE_BASE = FAST_RUB_BASE + FAST_RUB_COUNT;
static constexpr uint32_t FAST_SEQUENCE_COUNT = 14; // exit, switch and idle sequences
static constexpr uint32_t FAST_SEQUENCE_SLOTS = 64;
static constexpr uint32_t FAST_FRAMES_PER_CHARACTER =
    FAST_SEQUENCE_BASE + FAST_SEQUENCE_COUNT * FAST_SEQUENCE_SLOTS;

struct FastHeadBounds { float center_x, center_y, radius_x, radius_y; };
struct FastFrameIndex { uint32_t offset, size; FastHeadBounds head; };
struct FastSequenceMeta { uint32_t count, hold_ms; uint32_t timestamps[FAST_SEQUENCE_SLOTS]; };
struct FastFramesHeader {
    char magic[8];
    uint32_t width, height, characters, frames_per_character, frame_bytes, total_bytes;
    uint8_t reserved[32];
    FastFrameIndex frames[2 * FAST_FRAMES_PER_CHARACTER];
    FastSequenceMeta sequences[2 * FAST_SEQUENCE_COUNT];
};
static_assert(sizeof(FastFrameIndex) == 24, "Fast frame index layout changed");
static_assert(sizeof(FastFramesHeader) == 64 + 2 * FAST_FRAMES_PER_CHARACTER * 24 + 2 * FAST_SEQUENCE_COUNT * sizeof(FastSequenceMeta),
              "Fast frame header layout changed");
