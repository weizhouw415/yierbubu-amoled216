#pragma once
#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_system.h"

struct PowerStatus {
    int percent = -1, mv = -1, usb = -1, charging = -1, present = -1;
    int power_on = -1, power_off = -1;

    static PowerStatus sample() {
        // AXP2101, on the existing touch bus. Never clear latched power events.
        static i2c_master_dev_handle_t pmu = nullptr;
        PowerStatus s;
        if (!pmu) {
            i2c_device_config_t config{};
            config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
            config.device_address = 0x34;
            config.scl_speed_hz = 100000;
            auto bus = bsp_i2c_get_handle();
            if (!bus || i2c_master_bus_add_device(bus, &config, &pmu) != ESP_OK) return s;
        }
        auto read = [](uint8_t reg) -> int {
            uint8_t value;
            return i2c_master_transmit_receive(pmu, &reg, 1, &value, 1, 20) == ESP_OK ? value : -1;
        };
        int status = read(0x00);
        if (status < 0) return s;
        s.present = (status >> 3) & 1;
        s.usb = (status >> 5) & 1;
        s.power_on = read(0x20);
        s.power_off = read(0x21);
        if (s.present) {
            int charge = read(0x01);
            if (charge >= 0) s.charging = (charge >> 5) == 1;
            int gauge = read(0x18);
            if (gauge >= 0 && (gauge & 8)) {
                int pct = read(0xa4);
                if (pct <= 100) s.percent = pct;
            }
            uint8_t reg = 0x34, voltage[2];
            if (i2c_master_transmit_receive(pmu, &reg, 1, voltage, 2, 20) == ESP_OK) {
                int mv = ((voltage[0] & 31) << 8) | voltage[1];
                if (mv > 0 && mv < 5000) s.mv = mv;
            }
        }
        return s;
    }

    void log() const {
        ESP_LOGI("YierPower", "reset=%d on=%d off=%d usb=%d present=%d charging=%d pct=%d mv=%d",
                 (int)esp_reset_reason(), power_on, power_off, usb, present, charging, percent, mv);
    }
};
