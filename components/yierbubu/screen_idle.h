#pragma once
#include <stdint.h>

class ScreenIdle {
public:
    explicit ScreenIdle(uint32_t timeout_ms = 20u * 60u * 1000u) : timeout_ms_(timeout_ms) {}
    void reset(uint32_t now) { last_activity_ = now; sleeping_ = false; }
    bool due(uint32_t now) const { return !sleeping_ && static_cast<uint32_t>(now - last_activity_) >= timeout_ms_; }
    void sleep() { sleeping_ = true; }
    bool activity(uint32_t now) { last_activity_ = now; bool was = sleeping_; sleeping_ = false; return was; }
    bool sleeping() const { return sleeping_; }
private:
    uint32_t timeout_ms_, last_activity_ = 0;
    bool sleeping_ = false;
};

class SyncedClock {
public:
    bool set(int64_t epoch_seconds, int32_t utc_offset_seconds, uint32_t now) {
        if (epoch_seconds < 1577836800LL || utc_offset_seconds < -50400 || utc_offset_seconds > 50400) return false;
        epoch_ = epoch_seconds; offset_ = utc_offset_seconds; base_ = now; valid_ = true; return true;
    }
    bool valid() const { return valid_; }
    int64_t local_epoch(uint32_t now) const { return epoch_ + offset_ + static_cast<uint32_t>(now - base_) / 1000u; }
private:
    int64_t epoch_ = 0;
    int32_t offset_ = 0;
    uint32_t base_ = 0;
    bool valid_ = false;
};
