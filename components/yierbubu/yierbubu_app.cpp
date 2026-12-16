#include "aod_portraits.h"
// Brookesia launcher integration for the board-side YIERBUBU renderer.
// The renderer is adapted from RedIce007/YIERBUBU (MIT); the sprite assets
// are for the owner's personal use and are not part of the upstream licence.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <new>

#include "esp_brookesia.hpp"
#include "esp_heap_caps.h"
#include "esp_lib_utils.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "power_status.h"
#include "nvs.h"
#include "bsp/display.h"
#include "lvgl.h"
#include "canvas2d.h"
#include "orig_bear.h"
#include "orig_devices.h"
#include "pet_logic.h"
#include "pet_ble.h"
#include "pet_sprites.h"
#include "fast_frames.h"
#include "screen_idle.h"
#include "bsp/esp-bsp.h"

namespace esp_brookesia::apps {
namespace {
// Pre-render at the panel's native 480px resolution.
constexpr int kWidth = 480;
constexpr int kHeight = 480;
constexpr int kDisplaySize = 480;
constexpr uint32_t kFrameMs = 50;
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
        screen_idle_.reset(now_ms());
        aod_ = nullptr;
        aod_time_ = nullptr;
        aod_date_ = nullptr;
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
        lv_image_set_scale(canvas_, 256); // native 1x panel resolution.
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
        leave_aod();
        if (orientation_current_ != 0) { lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0); orientation_current_=0; }
        if (timer_) lv_timer_pause(timer_);
        timer_ = nullptr; // Brookesia owns and recycles the timer and canvas.
        canvas_ = nullptr;
        touch_target_ = nullptr;
        touched_key_ = nullptr;
        rubbing_ = false;
        return true;
    }
    bool pause() override { leave_aod(); if (timer_) lv_timer_pause(timer_); return true; }
    bool resume() override { screen_idle_.reset(now_ms()); if (timer_) lv_timer_resume(timer_); return true; }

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
    ScreenIdle screen_idle_;
    SyncedClock clock_;
    lv_obj_t *aod_ = nullptr, *aod_time_ = nullptr, *aod_date_ = nullptr, *aod_battery_ = nullptr;
    uint32_t last_battery_check_ = 0;
    int saved_brightness_ = 100;
    int displayed_minute_ = -1;
    uint32_t last_clock_check_ = 0;

    static void aod_portrait(lv_obj_t *parent, int x, int y, const uint8_t *pixels)
    {
        // The two images are generated locally from the original character artwork.
        static lv_image_dsc_t images[2]{};
        static unsigned next = 0;
        lv_image_dsc_t &image = images[next++ % 2];
        image.header.magic = LV_IMAGE_HEADER_MAGIC;
        image.header.cf = LV_COLOR_FORMAT_RGB565;
        image.header.w = 104;
        image.header.h = 84;
        image.data_size = 104 * 84 * 2;
        image.data = pixels;
        lv_obj_t *obj = lv_image_create(parent);
        lv_image_set_src(obj, &image);
        lv_obj_set_pos(obj, x, y);
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    }

    i2c_master_dev_handle_t orientation_sensor_ = nullptr;
    uint32_t orientation_last_ = 0, orientation_since_ = 0;
    int orientation_current_ = 0, orientation_candidate_ = -1;
    int baseline_axis_ = -1;
    bool orientation_initialized_ = false;
    PowerStatus power_;

    void orientation_tick(uint32_t now)
    {
        if (now - orientation_last_ < 250) return;
        orientation_last_ = now;
        auto reg_read = [&](uint8_t reg, uint8_t *out, size_t len) {
            return i2c_master_transmit_receive(orientation_sensor_, &reg, 1, out, len, 20) == ESP_OK;
        };
        if (!orientation_initialized_) {
            auto bus = bsp_i2c_get_handle();
            if (!bus) return;
            i2c_device_config_t cfg{}; cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7; cfg.device_address = 0x6b; cfg.scl_speed_hz = 100000;
            if (i2c_master_bus_add_device(bus, &cfg, &orientation_sensor_) != ESP_OK) return;
            uint8_t id = 0;
            if (!reg_read(0x00, &id, 1) || id != 0x05) { i2c_master_bus_rm_device(orientation_sensor_); orientation_sensor_=nullptr; return; }
            const uint8_t init[][2] = {{0x02,0x40},{0x03,0x06},{0x08,0x01}};
            for (auto &cmd : init) if (i2c_master_transmit(orientation_sensor_,cmd,2,20)!=ESP_OK) return;
            nvs_handle_t h;
            if (nvs_open("yier_orient", NVS_READONLY, &h) == ESP_OK) { int32_t v; if (nvs_get_i32(h,"baseline",&v)==ESP_OK && v>=0 && v<4) baseline_axis_=v; nvs_close(h); }
            orientation_initialized_ = true;
            ESP_LOGI("YierBubu", "Orientation sensor ready baseline=%d", baseline_axis_);
            return;
        }
        uint8_t v[6]; if (!reg_read(0x35,v,6)) return;
        int x=(int16_t)(v[0]|v[1]<<8), y=(int16_t)(v[2]|v[3]<<8), z=(int16_t)(v[4]|v[5]<<8);
        int ax=abs(x), ay=abs(y), az=abs(z);
        int largest = ax>ay?ax:ay, smallest = ax>ay?ay:ax;
        if (largest < 8000 || largest < smallest * 13 / 10 || largest < az * 11 / 10) { orientation_candidate_=-1; return; }
        int direction = ax>ay ? (x>0 ? 0 : 2) : (y>0 ? 1 : 3);
        if (direction != orientation_candidate_) { orientation_candidate_=direction; orientation_since_=now; return; }
        if (now-orientation_since_ < 1500) return;
        if (baseline_axis_<0) {
            baseline_axis_=direction;
            nvs_handle_t h; if(nvs_open("yier_orient",NVS_READWRITE,&h)==ESP_OK) { nvs_set_i32(h,"baseline",baseline_axis_); nvs_commit(h); nvs_close(h); }
            ESP_LOGI("YierBubu", "Orientation baseline=%d x=%d y=%d z=%d",direction,x,y,z);
        }
        int rotation=(direction-baseline_axis_+4)%4;
        if (rotation == orientation_current_) return;
        orientation_current_=rotation;
        lv_display_set_rotation(lv_display_get_default(),(lv_display_rotation_t)rotation);
        lv_obj_invalidate(lv_screen_active());
        ESP_LOGI("YierBubu", "Orientation=%d x=%d y=%d z=%d",rotation,x,y,z);
    }

    void update_battery(uint32_t now)
    {
        last_battery_check_ = now;
        power_ = PowerStatus::sample();
        power_.log();
        if (!aod_battery_) return;
        char text[32];
        uint32_t color = 0xcab8aa;
        if (power_.present == 0) {
            snprintf(text, sizeof(text), "NO BATTERY");
        } else if (power_.percent < 0) {
            snprintf(text, sizeof(text), "BAT --");
        } else {
            snprintf(text, sizeof(text), "BAT %d%%%s", power_.percent, power_.charging == 1 ? "  CHARGING" : "");
            if (power_.percent <= 20) color = 0xf19186;
        }
        lv_label_set_text(aod_battery_, text);
        lv_obj_set_style_text_color(aod_battery_, lv_color_hex(color), 0);
        lv_obj_align(aod_battery_, LV_ALIGN_TOP_MID, 0, 70);
        ESP_LOGI("YierBubu", "Clock battery: %s", text);
    }

    void update_aod_clock(uint32_t now)
    {
        if (!aod_time_ || !aod_date_) return;
        if (!clock_.valid()) {
            if (displayed_minute_ != -2) {
                lv_label_set_text(aod_time_, "--:--");
                lv_label_set_text(aod_date_, "WAITING FOR MAC");
                lv_obj_align(aod_time_, LV_ALIGN_CENTER, 0, 18);
                lv_obj_align(aod_date_, LV_ALIGN_CENTER, 0, 82);
                displayed_minute_ = -2;
            }
            return;
        }
        const time_t local = static_cast<time_t>(clock_.local_epoch(now));
        struct tm t{};
        if (!gmtime_r(&local, &t)) return;
        const int minute = t.tm_hour * 60 + t.tm_min;
        if (minute == displayed_minute_) return;
        displayed_minute_ = minute;
        char text[32];
        snprintf(text, sizeof(text), "%02d:%02d", t.tm_hour, t.tm_min);
        lv_label_set_text(aod_time_, text);
        lv_obj_update_layout(aod_time_);
        lv_obj_set_style_transform_pivot_x(aod_time_, lv_obj_get_width(aod_time_) / 2, 0);
        lv_obj_set_style_transform_pivot_y(aod_time_, lv_obj_get_height(aod_time_) / 2, 0);
        static const char *week[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
        snprintf(text, sizeof(text), "%02d / %02d    %s", t.tm_mon + 1, t.tm_mday, week[t.tm_wday]);
        lv_label_set_text(aod_date_, text);
        // Move a few pixels each minute to reduce OLED wear.
        const int dx = (t.tm_min % 3 - 1) * 4;
        lv_obj_align(aod_time_, LV_ALIGN_CENTER, dx, 18);
        lv_obj_align(aod_date_, LV_ALIGN_CENTER, dx, 82);
    }

    static void aod_touch(lv_event_t *event)
    {
        if (lv_event_get_code(event) != LV_EVENT_PRESSED) return;
        auto *self = static_cast<YierBubuApp *>(lv_event_get_user_data(event));
        self->note_activity(now_ms());
        self->logic_.wake(now_ms());
    }

    void enter_aod(uint32_t now)
    {
        if (aod_ || !canvas_) return;
        aod_ = lv_obj_create(lv_screen_active());
        if (!aod_) return;
        lv_obj_remove_style_all(aod_);
        lv_obj_set_size(aod_, kDisplaySize, kDisplaySize);
        lv_obj_center(aod_);
        lv_obj_remove_flag(aod_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(aod_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(aod_, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(aod_, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(aod_, aod_touch, LV_EVENT_PRESSED, this);
        aod_battery_ = lv_label_create(aod_);
        lv_obj_set_style_text_font(aod_battery_, &lv_font_montserrat_20, 0);
        update_battery(now);
        aod_portrait(aod_, 131, 119, aod_portrait_0);
        aod_portrait(aod_, 245, 119, aod_portrait_1);
        aod_time_ = lv_label_create(aod_);
        lv_obj_set_style_text_font(aod_time_, &lv_font_montserrat_44, 0);
        lv_obj_set_style_text_color(aod_time_, lv_color_hex(0xfff5eb), 0);
        lv_obj_set_style_transform_scale(aod_time_, 512, 0);
        lv_obj_set_style_transform_pivot_x(aod_time_, 0, 0);
        lv_obj_set_style_transform_pivot_y(aod_time_, 0, 0);
        aod_date_ = lv_label_create(aod_);
        lv_obj_set_style_text_font(aod_date_, &lv_font_montserrat_22, 0);
        lv_obj_set_style_text_color(aod_date_, lv_color_hex(0xcab8aa), 0);
        lv_obj_t *caption = lv_label_create(aod_);
        lv_label_set_text(caption, "YIER  &  BUBU");
        lv_obj_set_style_text_font(caption, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(caption, lv_color_hex(0xa89487), 0);
        lv_obj_align(caption, LV_ALIGN_BOTTOM_MID, 0, -86);
        displayed_minute_ = -1;
        update_aod_clock(now);
        saved_brightness_ = bsp_display_brightness_get();
        if (saved_brightness_ < 1) saved_brightness_ = 100;
        if (bsp_display_brightness_set(40) != ESP_OK) {
            ESP_LOGW("YierBubu", "Could not reduce display brightness");
        }
        screen_idle_.sleep();
        ESP_LOGI("YierBubu", "Entering clock display after 20 minutes of inactivity");
    }

    void leave_aod()
    {
        if (!aod_) return;
        lv_obj_add_flag(aod_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_delete_async(aod_);
        aod_ = nullptr; aod_time_ = nullptr; aod_date_ = nullptr; aod_battery_ = nullptr;
        if (bsp_display_brightness_set(saved_brightness_) != ESP_OK)
            ESP_LOGW("YierBubu", "Could not restore display brightness");
        if (canvas_) lv_obj_invalidate(lv_screen_active());
        fast_last_character_ = fast_last_frame_ = -1;
        next_render_ = 0;
        ESP_LOGI("YierBubu", "Woke from clock display");
    }

    void note_activity(uint32_t now)
    {
        if (screen_idle_.activity(now)) leave_aod();
    }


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
                const SeqId id = is_exit ? SEQ_EXIT : SEQ_SWITCH;
                const uint32_t count = sprite_fast_sequence_count(character, id);
                uint32_t index;
                if (count) {
                    const uint32_t t = elapsed < duration ? elapsed : duration;
                    index = sprite_fast_sequence_index(character, id,
                              (!is_exit && logic_.character == BUBU) ? duration - t : t);
                } else {
                    index = sprite_switch_index(elapsed, duration, seq->count,
                                                !is_exit && logic_.character == BUBU);
                }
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
                uint32_t index;
                if (sprite_fast_sequence_count(character, sequence)) {
                    const uint32_t hold = sprite_fast_sequence_hold(character, sequence);
                    uint32_t t = exiting ? hold + (now - logic_.idleExit.at) : elapsed;
                    if (!exiting && !idle_is_short(logic_.activeIdle) && hold > seq->enter_ms && t >= hold)
                        t = seq->enter_ms + (t - seq->enter_ms) % (hold - seq->enter_ms);
                    index = sprite_fast_sequence_index(character, sequence, t);
                } else index = sprite_frame_for(*seq, elapsed, exiting);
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
        c.translate(0, 40);
        c.scale(0.8f, 0.8f);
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
            if (line[0] == 'K' || line[0] == 'D' || line[0] == 'U' || line[0] == 'M' || line[0] == 'B')
                self->note_activity(now);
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
            case 'T': {
                long long epoch; int offset;
                if (sscanf(line + 1, "%lld,%d", &epoch, &offset) == 2 && self->clock_.set(epoch, offset, now)) {
                    self->displayed_minute_ = -1;
                    if (self->aod_) self->update_aod_clock(now);
                }
                break;
            }
            case 'P': pet_ble_notify("PONG\n"); break;
            default: break;
            }
        }
        self->orientation_tick(now);
        if (!self->last_battery_check_ || now - self->last_battery_check_ >= 15000)
            self->update_battery(now);
        if (pet_ble_connected() && now - self->last_status_ >= 5000) {
            self->last_status_ = now;
            char status[80];
            snprintf(status, sizeof(status), "S%d,%d,%lu,%d mv=%d usb=%d chg=%d aod=%d off=%d up=%lu\n", self->logic_.activeIdle != IK_NONE,
                     self->logic_.character == BUBU, static_cast<unsigned long>(self->key_count_),
                     self->power_.percent, self->power_.mv, self->power_.usb, self->power_.charging,
                     self->screen_idle_.sleeping(), self->power_.power_off, (unsigned long)(now / 1000));
            pet_ble_notify(status);
        }
        if (self->screen_idle_.due(now)) self->enter_aod(now);
        if (self->screen_idle_.sleeping()) {
            if (now - self->last_clock_check_ >= 1000) {
                self->last_clock_check_ = now;
                self->update_aod_clock(now);
            }
            return;
        }
        self->logic_.tick(now);
        // A full software-rendered frame can exceed the nominal timer period
        // on ESP32. Leave at least as much time between frames as rendering
        // took, so touch, the desktop and background tasks stay responsive.
        if (static_cast<int32_t>(now - self->next_render_) >= 0) {
            const uint32_t start = now_ms();
            self->render(now);
            const uint32_t duration = now_ms() - start;
            const uint32_t rest = duration < 30 ? 30 : (duration > 1000 ? 1000 : duration);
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
            self->note_activity(now);
            self->next_render_ = now;
            self->touched_key_ = keyAtPoint(x, y, self->logic_.devicesFacePet, self->logic_.layout);
            if (self->touched_key_) {
                ESP_LOGI("YierBubu", "Touch: keyboard");
                self->remember_key(self->touched_key_->code.c_str(), now, true);
                self->logic_.keyDown(self->touched_key_->code.c_str(), now);
            } else if (self->on_head(display_x, display_y)) {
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
