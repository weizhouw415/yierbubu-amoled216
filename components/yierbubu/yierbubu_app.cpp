// Brookesia launcher integration for the board-side YIERBUBU renderer.
// The renderer is adapted from RedIce007/YIERBUBU (MIT); the sprite assets
// are for the owner's personal use and are not part of the upstream licence.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

#include "esp_brookesia.hpp"
#include "esp_heap_caps.h"
#include "esp_lib_utils.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "canvas2d.h"
#include "orig_bear.h"
#include "orig_devices.h"
#include "pet_logic.h"
#include "pet_ble.h"
#include "pet_sprites.h"
#include "fast_frames.h"

namespace esp_brookesia::apps {
namespace {
// Render at half resolution and let LVGL scale to the physical 480px panel.
// Pixel work in the software renderer drops by roughly 4x on the ESP32-S3.
constexpr int kWidth = 240;
constexpr int kHeight = 240;
constexpr int kDisplaySize = 480;
constexpr uint32_t kFrameMs = 100;
uint32_t now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

SeqId idle_sequence(IdleKind kind)
{
    switch (kind) {
    case IK_FISHING: return SEQ_FISHING;
    case IK_PHONE: return SEQ_PHONE;
    case IK_SLEEP: return SEQ_SLEEP;
    case IK_TEA: return SEQ_TEA;
    case IK_BOBA: return SEQ_BOBA;
    case IK_NOODLE: return SEQ_NOODLE;
    case IK_DRUMSTICK: return SEQ_DRUMSTICK;
    case IK_WHISTLE: return SEQ_WHISTLE;
    case IK_NOSEPICK: return SEQ_NOSEPICK;
    case IK_CHEEKRUB: return SEQ_CHEEKRUB;
    case IK_STRETCH: return SEQ_STRETCH;
    case IK_MAKEUP: return SEQ_MAKEUP;
    default: return SEQ_COUNT;
    }
}
}

class YierBubuApp final : public systems::phone::App {
public:
    YierBubuApp() : App("Yier Bubu", nullptr, true, false, true) {}

protected:
    bool run() override
    {
        if (!buffer_) {
            buffer_ = static_cast<uint16_t *>(heap_caps_malloc(kWidth * kHeight * 2, MALLOC_CAP_SPIRAM));
            if (!buffer_) {
                ESP_LOGE("YierBubu", "Unable to allocate scene buffer");
                return false;
            }
            painter_.reset(new (std::nothrow) Canvas2D(buffer_, kWidth, kHeight));
            if (!painter_) {
                free(buffer_);
                buffer_ = nullptr;
                return false;
            }
        }
        if (!sprites_mount()) return false;
        logic_ = PetLogic{};
        logic_.init(now_ms());
        key_held_ = false;
        last_input_mouse_ = false;
        key_frame_ = -1;
        key_code_[0] = '\0';
        reaction_until_ = mouse_reaction_until_ = 0;
        ESP_LOGI("YierBubu", "Before BLE: free DMA=%u, largest DMA block=%u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
        if (!pet_ble_start()) ESP_LOGW("YierBubu", "BLE unavailable; touch controls remain available");
        ESP_LOGI("YierBubu", "After BLE: free DMA=%u, largest DMA block=%u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
        char stale[64];
        while (pet_ble_receive(stale, sizeof(stale))) {}
        fast_last_character_ = -1;
        fast_last_frame_ = -1;
        canvas_ = lv_canvas_create(lv_screen_active());
        if (!canvas_) return false;
        lv_canvas_set_buffer(canvas_, buffer_, kWidth, kHeight, LV_COLOR_FORMAT_RGB565);
        lv_obj_center(canvas_);
        lv_image_set_scale(canvas_, 512); // LVGL's 256 means 1x.
        lv_obj_remove_flag(canvas_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(canvas_, LV_OBJ_FLAG_CLICKABLE);
        // The visual image is 2x larger than its underlying LVGL object. Use
        // a transparent full-size target so touch covers the whole picture.
        touch_target_ = lv_obj_create(lv_screen_active());
        if (!touch_target_) return false;
        lv_obj_remove_style_all(touch_target_);
        lv_obj_set_size(touch_target_, kDisplaySize, kDisplaySize);
        lv_obj_center(touch_target_);
        lv_obj_remove_flag(touch_target_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(touch_target_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(touch_target_, on_touch, LV_EVENT_ALL, this);
        const uint32_t render_started = now_ms();
        render(render_started);
        ESP_LOGI("YierBubu", "Initial frame rendered in %u ms", (unsigned)(now_ms() - render_started));
        next_render_ = now_ms() + 250;
        render_samples_ = 0;
        timer_ = lv_timer_create(on_frame, kFrameMs, this);
        return timer_ != nullptr;
    }

    bool back() override { return notifyCoreClosed(); }
    bool close() override
    {
        if (timer_) lv_timer_pause(timer_);
        timer_ = nullptr; // Brookesia owns and recycles the timer and canvas.
        canvas_ = nullptr;
        touch_target_ = nullptr;
        touched_key_ = nullptr;
        rubbing_ = false;
        return true;
    }
    bool pause() override { if (timer_) lv_timer_pause(timer_); return true; }
    bool resume() override { if (timer_) lv_timer_resume(timer_); return true; }

private:
    uint16_t *buffer_ = nullptr; // Retained across open/close to avoid fragmentation.
    std::unique_ptr<Canvas2D> painter_;
    lv_obj_t *canvas_ = nullptr;
    lv_obj_t *touch_target_ = nullptr;
    lv_timer_t *timer_ = nullptr;
    PetLogic logic_;
    HeadHitArea head_{};
    bool head_valid_ = false;
    const KeyPlacement *touched_key_ = nullptr;
    bool rubbing_ = false;
    float rub_x_ = 0, rub_y_ = 0;
    uint32_t last_tap_ = 0;
    uint32_t last_status_ = 0;
    uint32_t key_count_ = 0;
    uint32_t next_render_ = 0;
    uint8_t render_samples_ = 0;
    uint32_t reaction_until_ = 0;
    int rub_frame_ = FAST_RUB_BASE;
    bool fast_head_valid_ = false;
    float fast_head_x_ = 0, fast_head_y_ = 0, fast_head_rx_ = 0, fast_head_ry_ = 0;
    int fast_last_character_ = -1, fast_last_frame_ = -1;
    int key_frame_ = -1;
    char key_code_[64] = {};
    bool key_held_ = false, last_input_mouse_ = false;
    uint32_t mouse_reaction_until_ = 0;

    Workstation workstation() const
    {
        Workstation ws;
        ws.pressDepths = logic_.depths;
        ws.mouse = logic_.mouse;
        ws.mouseButtons = logic_.mouseButtons;
        ws.devicesFacePet = logic_.devicesFacePet;
        ws.keyboardLayout = logic_.layout;
        return ws;
    }

    bool render_fast(int character, int frame)
    {
        if (character == fast_last_character_ && frame == fast_last_frame_) return true;
        if (!sprite_fast_blit(buffer_, character, frame)) return false;
        fast_last_character_ = character;
        fast_last_frame_ = frame;
        fast_head_valid_ = sprite_fast_head(character, frame, &fast_head_x_, &fast_head_y_,
                                           &fast_head_rx_, &fast_head_ry_);
        head_valid_ = false;
        lv_obj_invalidate(canvas_);
        return true;
    }

    void remember_key(const char *code, uint32_t now, bool held)
    {
        key_frame_ = sprite_fast_key_frame(code);
        if (key_frame_ < 0) return;
        snprintf(key_code_, sizeof(key_code_), "%s", code);
        key_held_ = held;
        reaction_until_ = now + 250;
        last_input_mouse_ = false;
        next_render_ = now;
    }

    void render(uint32_t now)
    {
        if (!canvas_ || !painter_) return;
        auto &c = *painter_;
        const int character = logic_.character == YIER ? 0 : 1;
        if (logic_.exitActive || logic_.switchActive) {
            const bool is_exit = logic_.exitActive;
            const SpriteSeq *seq = sprite_seq(character, is_exit ? SEQ_EXIT : SEQ_SWITCH);
            if (seq && seq->count) {
                const uint32_t elapsed = now - (is_exit ? logic_.exitStartedAt : logic_.switchStartedAt);
                const uint32_t duration = is_exit ? 2700 : 4720;
                uint32_t index = sprite_switch_index(elapsed, duration, seq->count,
                                                     !is_exit && logic_.character == BUBU);
                const int fast_frame = FAST_SEQUENCE_BASE + (is_exit ? SEQ_EXIT : SEQ_SWITCH) * FAST_SEQUENCE_SLOTS + index;
                if (render_fast(character, fast_frame)) return;
                fast_last_character_ = fast_last_frame_ = -1;
                c.beginFrame();
                c.clear(C2DColor::hex("#f2f2f0"));
                sprite_blit(buffer_, seq->frames[index], 1.0f, kWidth);
            }
            head_valid_ = false;
            fast_head_valid_ = false;
            lv_obj_invalidate(canvas_);
            return;
        }
        float alpha = 1.0f;
        if (logic_.entranceActive) {
            alpha = c2d_smoothStep(c2d_clamp((now - logic_.entranceStartedAt) / 3000.0f, 0, 1));
        }
        bool overlay = false, exiting = false, fishing = false;
        SeqId sequence = SEQ_COUNT;
        uint32_t elapsed = 0;
        if (logic_.activeIdle == IK_FISHING || (logic_.idleExit.active && logic_.idleExit.kind == 1)) {
            overlay = fishing = true;
            sequence = SEQ_FISHING;
            elapsed = logic_.fishingElapsed;
            exiting = logic_.idleExit.active && logic_.activeIdle != IK_FISHING;
        } else if (logic_.activeIdle != IK_NONE && idle_is_desk(logic_.activeIdle)) {
            overlay = true;
            sequence = idle_sequence(logic_.activeIdle);
            elapsed = now - logic_.idleStartedAt;
        } else if (logic_.idleExit.active && logic_.idleExit.kind == 2) {
            overlay = exiting = true;
            sequence = idle_sequence(logic_.idleExit.from);
            elapsed = logic_.idleExit.elapsedMs + (now - logic_.idleExit.at);
        }
        if (overlay) {
            const SpriteSeq *seq = sprite_seq(character, sequence);
            if (seq && seq->count) {
                const int index = sprite_frame_for(*seq, elapsed, exiting);
                const int frame = FAST_SEQUENCE_BASE + sequence * FAST_SEQUENCE_SLOTS + index;
                if (render_fast(character, frame)) return;
            }
        } else {
            int frame = 0;
            if (rubbing_) frame = rub_frame_;
            else if (last_input_mouse_ && static_cast<int32_t>(mouse_reaction_until_ - now) > 0) {
                const MousePosition home = mouseHomeFor(logic_.layout);
                const float dx = logic_.mouse.x - home.x, dy = logic_.mouse.y - home.y;
                const int column = dx < -3 ? 0 : (dx > 3 ? 2 : 1);
                const int row = dy < -4 ? 0 : (dy > 4 ? 2 : 1);
                frame = FAST_MOUSE_BASE + row * 3 + column;
            }
            else if (key_frame_ >= 0 && (key_held_ || static_cast<int32_t>(reaction_until_ - now) > 0)) frame = key_frame_;
            if (render_fast(character, frame)) return;
        }
        fast_last_character_ = fast_last_frame_ = -1;
        c.beginFrame();
        c.clear(C2DColor::hex("#f2f2f0"));
        fast_head_valid_ = false;
        const SpriteSeq *chair = sprite_seq(character, character == 0 ? SEQ_CHAIR_PINK : SEQ_CHAIR_GRAY);
        if (chair && chair->count) sprite_blit(buffer_, chair->frames[overlay ? 0 : (chair->count > 1 ? 1 : 0)], alpha, kWidth);
        c.save();
        c.translate(0, 20);
        c.scale(0.4f, 0.4f);
        c.setGlobalAlpha(alpha);
        if (overlay) {
            const SpriteSeq *seq = sprite_seq(character, sequence);
            if (seq && seq->count) sprite_blit(buffer_, seq->frames[sprite_frame_for(*seq, elapsed, exiting)], 1.0f, kWidth);
            if (!fishing) drawWorkstation(c, workstation(), logic_.character);
            head_valid_ = false;
        } else {
            if (logic_.entranceActive) c.translate(0, 60 * (1 - alpha));
            Workstation ws = workstation();
            head_ = drawBearScene(c, logic_.hasLeft ? &logic_.leftPose : nullptr,
                                  logic_.hasRight ? &logic_.rightPose : nullptr,
                                  ws, logic_.character, logic_.facing, logic_.rub,
                                  logic_.hasSweat ? &logic_.sweat : nullptr,
                                  1, nullptr, logic_.typingLean);
            head_valid_ = true;
            drawCanvasKeyProjections(c, logic_.projections, static_cast<float>(now));
            drawMouseClickEffects(c, logic_.clickEffects, logic_.character == YIER, static_cast<float>(now));
        }
        c.restore();
        lv_obj_invalidate(canvas_);
    }

    bool on_head(float x, float y) const
    {
        if (fast_head_valid_) {
            const float dx = (x - fast_head_x_) / fast_head_rx_;
            const float dy = (y - fast_head_y_) / fast_head_ry_;
            return dx * dx + dy * dy < 1;
        }
        if (!head_valid_) return false;
        float cx, cy;
        head_.transform.transformPoint(120, 88, cx, cy);
        const float radius_x = 78 * hypotf(head_.transform.a, head_.transform.b);
        const float radius_y = 66 * hypotf(head_.transform.c, head_.transform.d);
        if (radius_x < 1 || radius_y < 1) return false;
        const float dx = (x - cx) / radius_x, dy = (y - cy) / radius_y;
        return dx * dx + dy * dy < 1;
    }

    static void on_frame(lv_timer_t *timer)
    {
        auto *self = static_cast<YierBubuApp *>(lv_timer_get_user_data(timer));
        const uint32_t now = now_ms();
        char line[64];
        for (int i = 0; i < 32 && pet_ble_receive(line, sizeof(line)); ++i) {
            int x = 0, y = 0;
            switch (line[0]) {
            case 'K':
                x = atoi(line + 1);
                if (x > 0 && x <= 1000) {
                    self->key_count_ += x; self->logic_.keyCount(x, now);
                    static const char *fallback[] = {"KeyF", "KeyJ", "KeyD", "KeyK", "KeyS", "KeyL", "KeyA", "Semicolon"};
                    self->remember_key(fallback[self->key_count_ % 8], now, false);
                }
                break;
            case 'D': ++self->key_count_; self->logic_.keyDown(line + 1, now);
                self->remember_key(line + 1, now, true); break;
            case 'U': self->logic_.keyUp(line + 1, now);
                if (strcmp(self->key_code_, line + 1) == 0) {
                    self->key_held_ = false; self->reaction_until_ = now + 150;
                }
                break;
            case 'M': if (sscanf(line + 1, "%d,%d", &x, &y) == 2) {
                self->logic_.mouseMove(x, y, now); self->mouse_reaction_until_ = now + 400;
                self->last_input_mouse_ = true; self->next_render_ = now;
            } break;
            case 'B': if (sscanf(line + 1, "%d,%d", &x, &y) == 2) {
                self->logic_.mouseButton(x, y != 0, now); self->mouse_reaction_until_ = now + 400;
                self->last_input_mouse_ = true; self->next_render_ = now;
            } break;
            case 'C': self->logic_.selectCharacter(atoi(line + 1) ? BUBU : YIER, now); break;
            case 'H': self->logic_.interact(IK_CHEEKRUB, now); break;
            case 'X': self->logic_.triggerExit(now); break;
            case 'P': pet_ble_notify("PONG\n"); break;
            default: break;
            }
        }
        if (pet_ble_connected() && now - self->last_status_ >= 5000) {
            self->last_status_ = now;
            char status[48];
            snprintf(status, sizeof(status), "S%d,%d,%lu,-1\n", self->logic_.activeIdle != IK_NONE,
                     self->logic_.character == BUBU, static_cast<unsigned long>(self->key_count_));
            pet_ble_notify(status);
        }
        self->logic_.tick(now);
        // A full software-rendered frame can exceed the nominal timer period
        // on ESP32. Leave at least as much time between frames as rendering
        // took, so touch, the desktop and background tasks stay responsive.
        if (static_cast<int32_t>(now - self->next_render_) >= 0) {
            const uint32_t start = now_ms();
            self->render(now);
            const uint32_t duration = now_ms() - start;
            const uint32_t rest = duration < 100 ? 100 : (duration > 1000 ? 1000 : duration);
            self->next_render_ = now_ms() + rest;
            if (self->render_samples_ < 3) {
                ESP_LOGI("YierBubu", "Frame rendered in %u ms; next in %u ms", (unsigned)duration, (unsigned)rest);
                ++self->render_samples_;
            }
        }
    }

    static void on_touch(lv_event_t *event)
    {
        auto *self = static_cast<YierBubuApp *>(lv_event_get_user_data(event));
        const lv_event_code_t code = lv_event_get_code(event);
        lv_indev_t *indev = lv_indev_active();
        if (!indev) return;
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        lv_area_t target_area;
        lv_obj_get_coords(self->touch_target_, &target_area);
        const float display_x = p.x - target_area.x1;
        const float display_y = p.y - target_area.y1;
        const float x = display_x / 0.8f, y = (display_y - 40) / 0.8f;
        const uint32_t now = now_ms();
        if (code == LV_EVENT_PRESSED) {
            self->next_render_ = now;
            self->touched_key_ = keyAtPoint(x, y, self->logic_.devicesFacePet, self->logic_.layout);
            if (self->touched_key_) {
                ESP_LOGI("YierBubu", "Touch: keyboard");
                self->remember_key(self->touched_key_->code.c_str(), now, true);
                self->logic_.keyDown(self->touched_key_->code.c_str(), now);
            } else if (self->on_head(display_x / 2, display_y / 2)) {
                ESP_LOGI("YierBubu", "Touch: head");
                self->rubbing_ = true;
                self->rub_frame_ = FAST_RUB_BASE;
                self->rub_x_ = x; self->rub_y_ = y;
                self->logic_.headRub(0, 0, true, now);
            } else {
                ESP_LOGI("YierBubu", "Touch: background");
                if (self->last_tap_ && now - self->last_tap_ < 400) {
                    self->logic_.selectCharacter(self->logic_.character == YIER ? BUBU : YIER, now);
                    self->last_tap_ = 0;
                } else {
                    self->logic_.wake(now);
                    self->last_tap_ = now;
                }
            }
        } else if (code == LV_EVENT_PRESSING && self->rubbing_) {
            float dx = x - self->rub_x_, dy = y - self->rub_y_;
            const float scale = fmaxf(1, hypotf(dx, dy) / 78);
            self->rub_frame_ = FAST_RUB_BASE + (dx < -8 ? 0 : (dx > 8 ? 1 : 2));
            self->next_render_ = now;
            self->logic_.headRub(dx / scale, dy / scale, true, now);
        } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
            if (self->touched_key_) {
                self->logic_.keyUp(self->touched_key_->code.c_str(), now);
                self->key_held_ = false;
                self->reaction_until_ = now + 150;
            }
            if (self->rubbing_) self->logic_.headRub(0, 0, false, now);
            self->touched_key_ = nullptr;
            self->rubbing_ = false;
            self->next_render_ = now;
        }
    }
};

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, YierBubuApp, "Yier Bubu", []() {
    return std::make_shared<YierBubuApp>();
})
} // namespace esp_brookesia::apps
