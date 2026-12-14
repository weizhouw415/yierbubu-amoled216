#include "pet_logic.h"
#include "idle_durations.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#if defined(ARDUINO) || defined(ESP_PLATFORM)
#include <esp_random.h>
#else
#include <stdlib.h>
static inline uint32_t esp_random() { return (uint32_t)rand() * 2654435761u; }
#endif

// constants verbatim from src/main.ts / idleActions.ts / fishing*.ts
static const float contactProgress = 0.75f;
static const float minTapProgress = 0.94f;
static const float changeKeySeconds = 0.06f;
static const uint32_t mouseIdleDelayMs = 350;
static const uint32_t typingIdleDelayMs = 450;
static const float keyReleaseForMouse = 0.38f;
static const uint32_t rapidKeyGapMs = 300;
static const uint32_t sweatDelayMs = 3000;
static const uint32_t sweatFadeMs = 240;
static const uint32_t idleDelayMs = 2 * 60000;
static const uint32_t deepSleepIdleMs = 8 * 60000;
// Make the original short idle actions visible on the small standalone board.
static const uint32_t shortIdleMinMs = 15000;
static const uint32_t shortIdleMaxMs = 25000;
static const float shortIdleTriggerChance = 1.0f;
static const uint32_t shortIdleCooldownMs = 60000;
static const uint32_t fishingExitMs = 1340;
static const uint32_t fishingEnterMs = 1740;
static const float fishingHandoff = 0.79f;
static const uint32_t fishingCycleStartMs = (uint32_t)(fishingEnterMs * fishingHandoff);
static const uint32_t fishingEntryOffsetMs = 62;
static const uint32_t fishingFrameMs = 90;
static const uint32_t exitMs = 2700;
static const uint32_t entranceMs = 3000;
static const uint32_t characterSwitchMs = 4720;

static float rnd01() { return (esp_random() & 0xFFFFFF) / 16777216.0f; }
static float approach(float value, float target, float blend, float tolerance) {
    float next = value + (target - value) * blend;
    return fabsf(next - target) < tolerance ? target : next;
}
static Point pt(C2DPoint p) { Point r; r.x = p.x; r.y = p.y; return r; }
static Point pt(MousePosition p) { Point r; r.x = p.x; r.y = p.y; return r; }
uint32_t idle_exit_ms(IdleKind k) { return IDLE_EXIT_MS[k]; }
static float pressDepthAt(float progress) {
    return fmaxf(0, (progress - contactProgress) / (1 - contactProgress));
}
static uint32_t hash_code(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

bool idle_is_short(IdleKind k) {
    switch (k) {
        case IK_TEA: case IK_BOBA: case IK_CHEEKRUB: case IK_STRETCH:
        case IK_WHISTLE: case IK_MAKEUP: case IK_NOSEPICK: return true;
        default: return false;
    }
}
bool idle_is_desk(IdleKind k) {
    return k != IK_NONE && k != IK_FISHING;
}
uint32_t idle_enter_ms(IdleKind k) { return IDLE_ENTER_MS[k]; }
uint32_t idle_duration_ms(IdleKind k) { return IDLE_ENTER_MS[k] + IDLE_CYCLE_MS[k] + IDLE_EXIT_MS[k]; }

void PetLogic::init(uint32_t now) {
    mouse = mouseHomeFor(layout);
    lastActivityAt = now;
    entranceActive = true;
    entranceStartedAt = now;
    prevTick = now;
    lastShortIdleEndedAt = 0;
    shortIdleAttemptedForAt = UINT32_MAX;
    shortIdleDelayMs = shortIdleMinMs + (uint32_t)(rnd01() * (shortIdleMaxMs - shortIdleMinMs));
    lastKeyPressAt = 0;
    typingStartedAt = 0;
    scheduleIdleTick(now);
}

KeyMotion *PetLogic::findMotion(const KeyPlacement *k) {
    for (auto &m : motions) if (m.key == k) return &m;
    return nullptr;
}
KeyMotion &PetLogic::motionFor(const KeyPlacement *k) {
    KeyMotion *m = findMotion(k);
    if (m) return *m;
    motions.emplace_back();
    motions.back().key = k;
    return motions.back();
}
bool PetLogic::hasHeldButton() const { return mb[0].held || mb[1].held || mb[2].held; }

void PetLogic::recordKeyPress(uint32_t now) {
    if (now - lastKeyPressAt > rapidKeyGapMs) typingStartedAt = now;
    lastKeyPressAt = now;
    if (now - typingStartedAt <= sweatDelayMs) return;
    if (!sweatOn) sweatStartedAt = now;
    sweatOn = true;
    sweatLastPressAt = now;
    sweatIdleUntil = now + rapidKeyGapMs + sweatFadeMs;
}
void PetLogic::clearSweat() { sweatOn = false; }
void PetLogic::clearTypingIdle() { leftMainUntil = 0; rightMainUntil = 0; }
void PetLogic::refreshMouseIdle(uint32_t now) { mouseIdleUntil = now + mouseIdleDelayMs; }

void PetLogic::noteHandKey(const KeyPlacement *key, bool expanded, uint32_t now) {
    uint32_t until = (isMainTypingKey(*key) && mouseIdleUntil == 0 && !hasHeldButton())
                         ? now + typingIdleDelayMs : 0;
    if (keyHand(*key, devicesFacePet, expanded) == H_LEFT) leftMainUntil = until;
    else rightMainUntil = until;
}

void PetLogic::hold(uint32_t source, const KeyPlacement *key, bool fromKeyboard, uint32_t now) {
    for (auto &p : inputs) if (p.first == source) return;
    if (fromKeyboard) recordKeyPress(now);
    KeyMotion &m = motionFor(key);
    inputs.emplace_back(source, key);
    if (m.holds++ > 0) return;
    m.expandedMousePaw = mouseIdleUntil == 0 && !hasHeldButton();
    m.completingTap = true;
    noteHandKey(key, m.expandedMousePaw, now);
    // move to end (most recent press order)
    KeyMotion copy = m;
    for (size_t i = 0; i < motions.size(); i++)
        if (motions[i].key == key) { motions.erase(motions.begin() + i); break; }
    motions.push_back(copy);
    if (!fishingFrameVisible && !switchActive && !entranceActive)
        addCanvasKeyProjection(projections, *key, character, devicesFacePet, layout, now);
}
void PetLogic::release(uint32_t source, uint32_t now) {
    for (size_t i = 0; i < inputs.size(); i++) {
        if (inputs[i].first != source) continue;
        const KeyPlacement *k = inputs[i].second;
        inputs.erase(inputs.begin() + i);
        KeyMotion *m = findMotion(k);
        if (m && --m->holds == 0) noteHandKey(m->key, m->expandedMousePaw, now);
        return;
    }
}

void PetLogic::keyDown(const char *code, uint32_t now) {
    if (exitActive) return;
    wake(now);
    if (idleManual) return;
    const KeyPlacement *key = keyForCode(code, layout);
    if (!key) return;
    hold(hash_code(code), key, true, now);
}
void PetLogic::keyUp(const char *code, uint32_t now) {
    if (exitActive) return;
    wake(now);
    release(hash_code(code), now);
}
void PetLogic::keyCount(int n, uint32_t now) {
    // poll-mode fallback: synthesize short taps on rotating home-row keys so
    // the pet still types along when per-key events are unavailable.
    static const char *home[] = {"KeyF", "KeyJ", "KeyD", "KeyK", "KeyS", "KeyL", "KeyA", "Semicolon"};
    for (int i = 0; i < n && i < 8; i++) {
        const char *code = home[syntheticKey++ % 8];
        const KeyPlacement *key = keyForCode(code, layout);
        if (!key) continue;
        wake(now);
        hold(0x80000000u | (syntheticKey & 7), key, true, now);
        release(0x80000000u | (syntheticKey & 7), now);
    }
}
void PetLogic::mouseMove(float dx, float dy, uint32_t now) {
    wake(now);
    if (idleManual) return;
    clearTypingIdle();
    if (!keyForMousePaw(true)) {
        MousePosition home = mouseHomeFor(layout);
        float direction = devicesFacePet ? -1 : 1;
        // board: deltas arrive already in scene-scale units from the bridge
        float ddx = direction * dx * 0.18f;
        float ddy = direction * dy * 0.18f;
        mouse.x = fmaxf(home.x - 10, fminf(home.x + 10, mouse.x + ddx));
        mouse.y = fmaxf(home.y - 12, fminf(home.y + 12, mouse.y + ddy));
    }
    refreshMouseIdle(now);
}
void PetLogic::mouseButton(int button, bool down, uint32_t now) {
    if (button < 0 || button > 2) return;
    wake(now);
    MouseButtonMotion &m = mb[button];
    if (down) {
        clearTypingIdle();
        refreshMouseIdle(now);
        if (!m.held) {
            m.held = true;
            m.completingTap = true;
            if (!fishingFrameVisible && !switchActive && !entranceActive && !exitActive)
                addMouseClickEffect(clickEffects, (MouseButton)button, mouse, devicesFacePet, now);
        }
        return;
    }
    if (!m.held) return;
    m.held = false;
    refreshMouseIdle(now);
}
void PetLogic::headRub(float dx, float dy, bool active, uint32_t now) {
    rubGesture = active;
    rubTargetX = dx;
    rubTargetY = dy;
    if (active) wake(now);
}
void PetLogic::selectCharacter(Character c, uint32_t now) {
    if (selectedCharacter == c) return;
    entranceActive = false;
    wakeFromIdle(now, true);
    selectedCharacter = c;
    projections.clear();
    clickEffects.clear();
}
void PetLogic::triggerExit(uint32_t now) {
    if (exitActive) return;
    entranceActive = false;
    wakeFromIdle(now, true);
    projections.clear();
    clickEffects.clear();
    exitActive = true;
    exitStartedAt = now;
    gone = false;
}
void PetLogic::wake(uint32_t now) { wakeFromIdle(now, false); }

void PetLogic::interact(IdleKind k, uint32_t now) {
    if (exitActive || switchActive) return;
    entranceActive = false;
    idleExit.active = false;
    lastActivityAt = now;
    startIdle(k, now, true);
}

void PetLogic::wakeFromIdle(uint32_t now, bool force) {
    lastActivityAt = now;
    if (!force && idleManual) return;
    pendingSleep = false;
    if (gone) {
        gone = false;
        entranceActive = true;
        entranceStartedAt = now;
    }
    if (activeIdle != IK_NONE) {
        beginIdleExit(now, false, false);
        scheduleIdleTick(now);
        return;
    }
    scheduleIdleTick(now);
}

void PetLogic::startIdle(IdleKind k, uint32_t now, bool manual) {
    activeIdle = k;
    idleStartedAt = now;
    idleManual = manual;
    pendingSleep = false;
    projections.clear();
    clickEffects.clear();
}
void PetLogic::beginIdleExit(uint32_t now, bool queueSleep, bool keepManual) {
    if (activeIdle == IK_NONE) return;
    uint32_t elapsed = now - idleStartedAt;
    bool manual = keepManual && idleManual;
    if (idle_is_short(activeIdle)) lastShortIdleEndedAt = now;
    if (activeIdle == IK_FISHING) {
        idleExit = {true, 1, now, elapsed, IK_FISHING, manual};
    } else {
        idleExit = {true, 2, now, elapsed, activeIdle, manual};
    }
    activeIdle = IK_NONE;
    idleManual = false;
    pendingSleep = queueSleep;
}

IdleKind PetLogic::pickLongIdle(uint32_t now) {
    // late night 23:00-05:00 or >=8min idle -> sleep; else alternate fishing/phone
    if (now - lastActivityAt >= deepSleepIdleMs) return IK_SLEEP;
    IdleKind next;
    if (lastLongIdle != IK_NONE) next = lastLongIdle == IK_FISHING ? IK_PHONE : IK_FISHING;
    else next = rnd01() < 0.5f ? IK_FISHING : IK_PHONE;
    lastLongIdle = next;
    return next;
}
IdleKind PetLogic::pickShortIdle() {
    // weights from shortIdleActions; makeup only 一二, nosePick only 布布
    struct W { IdleKind k; int w; };
    W table[] = {
        {IK_TEA, 2}, {IK_BOBA, 2}, {IK_CHEEKRUB, 2}, {IK_STRETCH, 2},
        {IK_WHISTLE, 1},
        {IK_MAKEUP, character == YIER ? 2 : 0},
        {IK_NOSEPICK, character == BUBU ? 2 : 0},
    };
    int total = 0;
    for (auto &t : table) total += t.w;
    float draw = rnd01() * total;
    for (auto &t : table) {
        draw -= t.w;
        if (draw < 0) return t.k;
    }
    return IK_TEA;
}
uint32_t PetLogic::nextShortIdleAt() const {
    if (shortIdleAttemptedForAt == lastActivityAt) return UINT32_MAX;
    if (lastShortIdleEndedAt == 0) return lastActivityAt + shortIdleDelayMs;
    return fmaxf((float)(lastActivityAt + shortIdleDelayMs),
                 (float)(lastShortIdleEndedAt + shortIdleCooldownMs));
}
void PetLogic::scheduleIdleTick(uint32_t now) {
    if (entranceActive || exitActive) { idleTimerAt = UINT32_MAX; return; }
    if (activeIdle == IK_NONE) {
        if (pendingSleep || idleExit.active) { idleTimerAt = UINT32_MAX; return; }
        uint32_t due = fminf((float)(lastActivityAt + idleDelayMs), (float)nextShortIdleAt());
        int32_t wait = static_cast<int32_t>(due - now);
        idleTimerAt = now + (wait > 0 ? static_cast<uint32_t>(wait) : 1);
        return;
    }
    if (idle_is_short(activeIdle)) {
        uint32_t elapsed = now - idleStartedAt;
        uint32_t remaining = idle_duration_ms(activeIdle) - elapsed;
        if ((int32_t)remaining <= 0) { idleTimerAt = now; return; }
        uint32_t enter = idle_enter_ms(activeIdle);
        uint32_t wait = elapsed < enter ? enter - elapsed : 33;
        idleTimerAt = now + fminf(wait, remaining);
        return;
    }
    uint32_t deepRemaining = activeIdle != IK_SLEEP ? lastActivityAt + deepSleepIdleMs - now : UINT32_MAX;
    if (activeIdle != IK_SLEEP && (int32_t)deepRemaining <= 0) { idleTimerAt = now; return; }
    uint32_t elapsed = now - idleStartedAt;
    uint32_t enter = idle_enter_ms(activeIdle);
    uint32_t wait;
    if (elapsed < enter) wait = enter - elapsed;
    else if (activeIdle == IK_FISHING)
        wait = fishingFrameMs - (elapsed - fishingCycleStartMs + fishingEntryOffsetMs) % fishingFrameMs;
    else wait = 33;
    idleTimerAt = now + fminf(wait, deepRemaining);
}
void PetLogic::updateIdleScene(uint32_t now) {
    if (entranceActive || exitActive) return;
    if (activeIdle == IK_NONE) {
        if (pendingSleep || idleExit.active) return;
        if (now >= lastActivityAt + idleDelayMs) {
            startIdle(pickLongIdle(now), now);
        } else if (now >= nextShortIdleAt()) {
            shortIdleAttemptedForAt = lastActivityAt;
            shortIdleDelayMs = shortIdleMinMs + (uint32_t)(rnd01() * (shortIdleMaxMs - shortIdleMinMs));
            if (rnd01() < shortIdleTriggerChance) startIdle(pickShortIdle(), now);
            else { scheduleIdleTick(now); return; }
        } else { scheduleIdleTick(now); return; }
    } else if (idle_is_short(activeIdle)) {
        if (now - idleStartedAt >= idle_duration_ms(activeIdle)) {
            beginIdleExit(now);
            scheduleIdleTick(now);
            return;
        }
    } else if (activeIdle != IK_SLEEP && now >= lastActivityAt + deepSleepIdleMs) {
        beginIdleExit(now, true);
        scheduleIdleTick(now);
        return;
    }
    scheduleIdleTick(now);
}

void PetLogic::updateCharacterSwitch(uint32_t now) {
    if (!switchActive && selectedCharacter == character) return;
    if (switchActive && now - switchStartedAt >= characterSwitchMs) {
        character = switchTo;
        switchActive = false;
    }
    if (!switchActive && selectedCharacter != character && activeIdle == IK_NONE && !idleExit.active) {
        switchActive = true;
        switchTo = selectedCharacter;
        switchStartedAt = now;
    }
}

float PetLogic::fishingMotionAt(uint32_t now, uint32_t &elapsed, bool &visible) {
    if (activeIdle == IK_FISHING) {
        elapsed = now - idleStartedAt;
        float amount = fminf(1, elapsed / (float)fishingEnterMs);
        visible = amount > 0;
        return amount;
    }
    if (idleExit.active && idleExit.kind == 1) {
        float remaining = 1 - (now - idleExit.at) / (float)fishingExitMs;
        if (remaining <= 0) { idleExit.active = false; visible = false; return 0; }
        elapsed = idleExit.elapsedMs;
        float amount = fminf(1, elapsed / (float)fishingEnterMs) * remaining;
        visible = amount > 0;
        return amount;
    }
    visible = false;
    return 0;
}

KeyMotion *PetLogic::keyForMousePaw(bool mouseActive) {
    KeyMotion *target = nullptr;
    for (auto &m : motions) {
        if (keyHand(*m.key, devicesFacePet, m.expandedMousePaw) != H_LEFT) continue;
        bool finishingRelease = !mouseActive && left.target == m.key;
        if (m.holds > 0 || m.completingTap || m.progress > keyReleaseForMouse || finishingRelease)
            target = &m;
    }
    return target;
}
void PetLogic::updateHand(HandMotion &hand, const PawMotion *next, const void *id, float seconds) {
    if (!next) {
        hand.target = nullptr;
        hand.has_pose = false;
        hand.has_from = false;
        return;
    }
    if (hand.target != id) {
        hand.target = id;
        hand.from = hand.pose;
        hand.has_from = hand.has_pose;
        hand.travel = 0;
    }
    hand.travel = fminf(1, hand.travel + seconds / changeKeySeconds);
    if (hand.has_from && hand.travel < 1) {
        float mix = hand.travel * hand.travel * (3 - 2 * hand.travel);
        PawMotion p;
        p.aim.x = hand.from.aim.x + (next->aim.x - hand.from.aim.x) * mix;
        p.aim.y = hand.from.aim.y + (next->aim.y - hand.from.aim.y) * mix;
        p.swing = fmaxf(0, hand.from.swing + (next->swing - hand.from.swing) * mix - 0.26f * sinf(3.14159265f * mix));
        p.pressDepth = hand.from.pressDepth + (next->pressDepth - hand.from.pressDepth) * mix;
        p.mouseGrip = hand.from.mouseGrip * (1 - mix) + next->mouseGrip * mix;
        hand.pose = p;
        hand.has_pose = true;
        return;
    }
    hand.pose = *next;
    hand.has_pose = true;
    hand.has_from = false;
}

void PetLogic::updateScene(float seconds, uint32_t now) {
    bool mouseActive = mouseIdleUntil != 0 || hasHeldButton();
    mouseButtons.left = mb[0].progress;
    mouseButtons.right = mb[1].progress;
    mouseButtons.middle = mb[2].progress;
    KeyMotion *leftKeyMotion = keyForMousePaw(mouseActive);
    PawMotion leftTarget{};
    bool hasLeftTarget = false;
    const void *leftId = nullptr;
    if (leftKeyMotion) {
        float depth = pressDepthAt(leftKeyMotion->progress);
        leftTarget.aim = pt(keyPoint(*leftKeyMotion->key, depth, devicesFacePet, layout));
        leftTarget.swing = fminf(1, leftKeyMotion->progress / contactProgress);
        leftTarget.pressDepth = depth;
        leftTarget.mouseGrip = 0;
        hasLeftTarget = true;
        leftId = leftKeyMotion->key;
    }
    KeyMotion *rightTarget = nullptr;
    const KeyPlacement *activeKey = nullptr;
    depths.clear();
    for (auto &m : motions) {
        if (keyHand(*m.key, devicesFacePet, m.expandedMousePaw) == H_RIGHT) rightTarget = &m;
        if (m.holds > 0 || m.completingTap) activeKey = m.key;
        float depth = pressDepthAt(m.progress);
        if (depth > 0) depths.emplace_back(m.key, depth);
    }
    if (activeKey || motions.empty()) gazeKey = activeKey;
    facing = gazeKey ? keyPosition(*gazeKey, devicesFacePet).facing : F_LEFT;

    if (!hasLeftTarget && (mouseActive || left.target == (void *)1)) {
        float goal = mouseActive ? 1 : 0;
        float swing = approach(left.has_pose ? left.pose.swing : 0, goal,
                               1 - expf(-18 * seconds), 0.004f);
        if (swing > 0) {
            float clickPress = fmaxf(mouseButtons.left, fmaxf(mouseButtons.right, mouseButtons.middle));
            leftTarget.aim = pt(mouseGripPoint(mouse, devicesFacePet, mouseButtons));
            leftTarget.swing = swing;
            leftTarget.pressDepth = clickPress * 0.25f;
            leftTarget.mouseGrip = 1;
            hasLeftTarget = true;
            leftId = (void *)1;
        }
    }
    updateHand(left, hasLeftTarget ? &leftTarget : nullptr, leftId, seconds);
    PawMotion rightTargetPose{};
    bool hasRightTarget = false;
    if (rightTarget) {
        float depth = pressDepthAt(rightTarget->progress);
        rightTargetPose.aim = pt(keyPoint(*rightTarget->key, depth, devicesFacePet, layout));
        rightTargetPose.swing = fminf(1, rightTarget->progress / contactProgress);
        rightTargetPose.pressDepth = depth;
        hasRightTarget = true;
    }
    updateHand(right, hasRightTarget ? &rightTargetPose : nullptr,
               hasRightTarget ? (const void *)rightTarget->key : nullptr, seconds);
    leftPose = left.pose;
    hasLeft = left.has_pose;
    rightPose = right.pose;
    hasRight = right.has_pose;

    float typingGoal = 0;
    if (!mouseActive && !rubGesture) {
        bool leftMain = leftKeyMotion ? isMainTypingKey(*leftKeyMotion->key) : leftMainUntil > now;
        bool rightMain = rightTarget ? isMainTypingKey(*rightTarget->key) : rightMainUntil > now;
        if (leftMain && rightMain) typingGoal = 1;
    }
    float blend = 1 - expf(-(typingGoal > typingLean ? 12 : 8) * seconds);
    typingLean = approach(typingLean, typingGoal, blend, 0.004f);

    float rubBlend = 1 - expf(-(rubGesture ? 24 : 16) * seconds);
    rub.x = approach(rub.x, rubGesture ? rubTargetX : 0, rubBlend, 0.1f);
    rub.y = approach(rub.y, rubGesture ? rubTargetY : 0, rubBlend, 0.1f);
    rub.amount = approach(rub.amount, rubGesture ? 1 : 0, rubBlend, 0.006f);

    if (sweatOn) {
        sweat.elapsedMs = now - sweatStartedAt;
        sweat.opacity = 1 - fminf(1, fmaxf(0, (float)(now - sweatLastPressAt - rapidKeyGapMs) / sweatFadeMs));
        hasSweat = true;
        if (now >= sweatIdleUntil) { clearSweat(); hasSweat = false; }
    } else hasSweat = false;
}

void PetLogic::tick(uint32_t now) {
    float seconds = prevTick == 0 ? 1.0f / 60 : fminf((now - prevTick) / 1000.0f, 0.05f);
    prevTick = now;

    if (exitActive) {
        if (now - exitStartedAt >= exitMs) { exitActive = false; gone = true; }
        return;
    }
    if (entranceActive && now - entranceStartedAt >= entranceMs) {
        entranceActive = false;
        lastActivityAt = now;
        scheduleIdleTick(now);
    }
    updateCharacterSwitch(now);

    // key press progress (animate())
    for (size_t i = 0; i < motions.size(); i++) {
        KeyMotion &m = motions[i];
        float held = m.holds > 0 ? 1 : 0;
        float target = m.completingTap ? 1 : held;
        float speed = target > m.progress ? 19 : 17;
        m.progress += (target - m.progress) * (1 - expf(-speed * seconds));
        if (m.completingTap && m.progress >= minTapProgress) m.completingTap = false;
        if (!m.completingTap && fabsf(held - m.progress) < 0.005f) m.progress = held;
        if (m.progress == 0 && !m.completingTap && !held) {
            motions.erase(motions.begin() + i);
            i--;
        }
    }
    for (int b = 0; b < 3; b++) {
        MouseButtonMotion &m = mb[b];
        float held = m.held ? 1 : 0;
        float target = m.completingTap ? 1 : held;
        float speed = target > m.progress ? 26 : 18;
        m.progress += (target - m.progress) * (1 - expf(-speed * seconds));
        if (m.completingTap && m.progress >= 0.92f) m.completingTap = false;
        if (!m.completingTap && fabsf(held - m.progress) < 0.005f) m.progress = held;
    }
    updateScene(seconds, now);

    // idle exit completion
    if (idleExit.active && idleExit.kind == 2) {
        if (now - idleExit.at >= idle_exit_ms(idleExit.from)) idleExit.active = false;
    }
    uint32_t fElapsed;
    bool fVis;
    fishingAmount = fishingMotionAt(now, fElapsed, fVis);
    fishingElapsed = fElapsed;
    fishingFrameVisible = fishingAmount >= fishingHandoff;

    if (!fVis && activeIdle == IK_NONE && !idleExit.active && pendingSleep && !switchActive) {
        startIdle(IK_SLEEP, now);
    }
    if (now >= idleTimerAt) updateIdleScene(now);
    if (mouseIdleUntil != 0 && now >= mouseIdleUntil) mouseIdleUntil = 0;
}
