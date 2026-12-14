#pragma once
// Faithful C++ port of the YIERBUBU desktop pet state machine & motion model
// (MIT, RedIce007/YIERBUBU src/main.ts + idleActions.ts). Window management,
// rest reminders and pass-through cursor are intentionally omitted; idle
// *visuals* come from captured sprite sequences, all timing/probabilities
// below match the original constants.
#include <stdint.h>
#include <vector>
#include "orig_devices.h"
#include "orig_bear.h"

// unqualified aliases used throughout the port
constexpr Character YIER = Character::YIER;
constexpr Character BUBU = Character::BUBU;
constexpr KeyboardLayout KL_87 = KeyboardLayout::K87;
constexpr Facing F_LEFT = Facing::Left;
constexpr Facing F_CENTER = Facing::Center;
constexpr Facing F_RIGHT = Facing::Right;
constexpr Hand H_LEFT = Hand::Left;
constexpr Hand H_RIGHT = Hand::Right;

enum IdleKind {
    IK_NONE = 0, IK_FISHING, IK_PHONE, IK_SLEEP,
    IK_TEA, IK_BOBA, IK_NOODLE, IK_DRUMSTICK, IK_WHISTLE, IK_NOSEPICK,
    IK_CHEEKRUB, IK_STRETCH, IK_MAKEUP,
};
bool idle_is_short(IdleKind k);
bool idle_is_desk(IdleKind k);          // rendered as captured desk sprite
uint32_t idle_enter_ms(IdleKind k);
uint32_t idle_exit_ms(IdleKind k);
uint32_t idle_duration_ms(IdleKind k);  // enter+cycle(+exit where fixed)

struct KeyMotion {
    const KeyPlacement *key = nullptr;
    int holds = 0;
    float progress = 0;
    bool completingTap = false;
    bool expandedMousePaw = false;
};
struct HandMotion {
    const void *target = nullptr;       // KeyPlacement* or (void*)1 for mouse
    PawMotion pose{};
    bool has_pose = false;
    PawMotion from{};
    bool has_from = false;
    float travel = 1;
};
struct MouseButtonMotion {
    bool held = false;
    float progress = 0;
    bool completingTap = false;
};
struct IdleExitState {
    bool active = false;
    int kind = 0;                       // 1 fishing, 2 desk
    uint32_t at = 0;
    uint32_t elapsedMs = 0;
    IdleKind from = IK_NONE;
    bool manual = false;
};

class PetLogic {
public:
    void init(uint32_t now);
    void keyDown(const char *code, uint32_t now);
    void keyUp(const char *code, uint32_t now);
    void keyCount(int n, uint32_t now);          // poll-mode fallback taps
    void mouseMove(float dx, float dy, uint32_t now);
    void mouseButton(int button, bool down, uint32_t now);   // 0 left 1 right 2 middle
    void headRub(float dx, float dy, bool active, uint32_t now);
    void selectCharacter(Character c, uint32_t now);
    void triggerExit(uint32_t now);
    void wake(uint32_t now);                     // any activity
    void interact(IdleKind k, uint32_t now);   // manual short-idle trigger
    void tick(uint32_t now);

    // ---- renderer inputs ----
    Character character = YIER;
    Character selectedCharacter = YIER;
    std::vector<std::pair<const KeyPlacement *, float>> depths;
    MousePosition mouse{};
    MouseButtonDepths mouseButtons{};
    bool devicesFacePet = false;
    KeyboardLayout layout = KL_87;
    PawMotion leftPose{}, rightPose{};
    bool hasLeft = false, hasRight = false;
    Facing facing = F_LEFT;
    float typingLean = 0;
    HeadRubMotion rub{};
    SweatMotion sweat{};
    bool hasSweat = false;
    IdleKind activeIdle = IK_NONE;
    uint32_t idleStartedAt = 0;
    bool idleManual = false;
    IdleExitState idleExit;
    bool pendingSleep = false;
    bool entranceActive = true;
    uint32_t entranceStartedAt = 0;
    bool exitActive = false;
    uint32_t exitStartedAt = 0;
    bool gone = false;                  // board-only: after exit, empty chair
    bool switchActive = false;
    Character switchTo = YIER;
    uint32_t switchStartedAt = 0;
    float fishingAmount = 0;
    uint32_t fishingElapsed = 0;
    bool fishingFrameVisible = false;
    uint32_t lastActivityAt = 0;
    std::vector<MouseClickEffect> clickEffects;
    std::vector<CanvasKeyProjection> projections;

private:
    std::vector<std::pair<uint32_t, const KeyPlacement *>> inputs;   // source hash -> key
    bool rubGesture = false;
    float rubTargetX = 0, rubTargetY = 0;
    std::vector<KeyMotion> motions;                       // ordered by last press
    MouseButtonMotion mb[3];
    HandMotion left, right;
    const KeyPlacement *gazeKey = nullptr;
    uint32_t lastKeyPressAt = 0, typingStartedAt = 0;
    bool sweatOn = false;
    uint32_t sweatStartedAt = 0, sweatLastPressAt = 0, sweatIdleUntil = 0;
    uint32_t mouseIdleUntil = 0;
    uint32_t leftMainUntil = 0, rightMainUntil = 0;
    IdleKind lastLongIdle = IK_NONE;
    uint32_t lastShortIdleEndedAt = 0;
    uint32_t shortIdleAttemptedForAt = 0;
    uint32_t shortIdleDelayMs = 0;
    uint32_t idleTimerAt = 0;
    uint32_t prevTick = 0;
    uint32_t syntheticKey = 0;

    KeyMotion *findMotion(const KeyPlacement *k);
    KeyMotion &motionFor(const KeyPlacement *k);
    void hold(uint32_t source, const KeyPlacement *key, bool fromKeyboard, uint32_t now);
    void release(uint32_t source, uint32_t now);
    void recordKeyPress(uint32_t now);
    void noteHandKey(const KeyPlacement *key, bool expanded, uint32_t now);
    void clearTypingIdle();
    void clearSweat();
    void refreshMouseIdle(uint32_t now);
    bool hasHeldButton() const;
    KeyMotion *keyForMousePaw(bool mouseActive);
    void updateHand(HandMotion &hand, const PawMotion *target, const void *id, float seconds);
    void updateScene(float seconds, uint32_t now);
    void startIdle(IdleKind k, uint32_t now, bool manual = false);
    void beginIdleExit(uint32_t now, bool queueSleep = false, bool keepManual = true);
    void wakeFromIdle(uint32_t now, bool force = false);
    IdleKind pickLongIdle(uint32_t now);
    IdleKind pickShortIdle();
    uint32_t nextShortIdleAt() const;
    void scheduleIdleTick(uint32_t now);
    void updateIdleScene(uint32_t now);
    void updateCharacterSwitch(uint32_t now);
    float fishingMotionAt(uint32_t now, uint32_t &elapsed, bool &visible);
};
