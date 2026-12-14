#pragma once

#include <Arduino.h>

// CPU Frequency Scaling for ESP32-S3
//
// Typical current draw (CPU only, rough):
//   240 MHz  ~70-80 mA
//   160 MHz  ~50-60 mA
//    80 MHz  ~30-40 mA
//    40 MHz  ~15-20 mA  (low-power / lock screen mode)
//
// SPI peripherals and UART use their own clock dividers from the APB clock,
// so LoRa, e-ink, and GPS serial all work fine at 80MHz and 40MHz.

#ifdef ESP32

#ifndef CPU_FREQ_IDLE
#define CPU_FREQ_IDLE   80     // MHz — normal mesh listening
#endif

#ifndef CPU_FREQ_BOOST
#define CPU_FREQ_BOOST  240    // MHz — heavy processing
#endif

#ifndef CPU_FREQ_LOW_POWER
#define CPU_FREQ_LOW_POWER 80   // MHz — lock screen / idle standby (40 MHz breaks I2C)
#endif

#ifndef CPU_BOOST_TIMEOUT_MS
#define CPU_BOOST_TIMEOUT_MS  10000  // 10 seconds
#endif

// ---------------------------------------------------------------------------
// MECK_LOCK_PM (test builds on IoTThinks' rebuilt Arduino core only)
//
// While the screen is locked, the clock is handed to ESP-IDF power
// management: code still runs at CPU_FREQ_LOW_POWER, and the clock drops to
// MECK_LOCK_MIN_MHZ during the lock screen's loop rests. With
// MECK_LOCK_LIGHT_SLEEP also set, the chip may light-sleep during those
// rests. Unlocked, or while boosted (audio), power management is parked with
// all its speeds equal, so it never moves the clock and the code below runs
// it exactly as before. On the stock core esp_pm_configure() answers
// "not supported" and nothing changes.
// ---------------------------------------------------------------------------
#if defined(MECK_LOCK_PM)
  #include "esp_pm.h"
  #ifndef MECK_LOCK_MIN_MHZ
    #define MECK_LOCK_MIN_MHZ 10    // resting clock while locked (IoTThinks' companions use 10)
  #endif
  #if defined(MECK_LOCK_LIGHT_SLEEP)
    #define MECK_LOCK_LS true
  #else
    #define MECK_LOCK_LS false
  #endif
#endif

class CPUPowerManager {
public:
  CPUPowerManager() : _boosted(false), _lowPower(false), _boost_started(0) {}

  void begin() {
    setCpuFrequencyMhz(CPU_FREQ_IDLE);
    _boosted = false;
    _lowPower = false;
    MESH_DEBUG_PRINTLN("CPU power: idle at %d MHz", CPU_FREQ_IDLE);
  }

  void loop() {
    if (_boosted && (millis() - _boost_started >= CPU_BOOST_TIMEOUT_MS)) {
      // Return to low-power if locked, otherwise normal idle
      if (_lowPower) {
        setCpuFrequencyMhz(CPU_FREQ_LOW_POWER);
        MESH_DEBUG_PRINTLN("CPU power: boost expired, returning to low-power %d MHz", CPU_FREQ_LOW_POWER);
      } else {
        setCpuFrequencyMhz(CPU_FREQ_IDLE);
        MESH_DEBUG_PRINTLN("CPU power: idle at %d MHz", CPU_FREQ_IDLE);
      }
      _boosted = false;
#if defined(MECK_LOCK_PM)
      updatePm();
#endif
    }
#if defined(MECK_LOCK_PM) && defined(MECK_LOCK_LIGHT_SLEEP)
    updateUsbLock();
#endif
  }

  void setBoost() {
    if (!_boosted) {
      setCpuFrequencyMhz(CPU_FREQ_BOOST);
      _boosted = true;
      MESH_DEBUG_PRINTLN("CPU power: boosted to %d MHz", CPU_FREQ_BOOST);
    }
    _boost_started = millis();
#if defined(MECK_LOCK_PM)
    updatePm();
#endif
  }

  void setIdle() {
    if (_boosted) {
      setCpuFrequencyMhz(CPU_FREQ_IDLE);
      _boosted = false;
      MESH_DEBUG_PRINTLN("CPU power: idle at %d MHz", CPU_FREQ_IDLE);
    }
    if (_lowPower) {
      _lowPower = false;
    }
#if defined(MECK_LOCK_PM)
    updatePm();
#endif
  }

  // Low-power mode — drops CPU to 40 MHz for lock screen standby.
  // If currently boosted, the boost timeout will return to 40 MHz
  // instead of 80 MHz.
  void setLowPower() {
    _lowPower = true;
    if (!_boosted) {
      setCpuFrequencyMhz(CPU_FREQ_LOW_POWER);
      MESH_DEBUG_PRINTLN("CPU power: low-power at %d MHz", CPU_FREQ_LOW_POWER);
    }
    // If boosted, the loop() timeout will drop to low-power instead of idle
#if defined(MECK_LOCK_PM)
    updatePm();
#endif
  }

  // Exit low-power mode — returns to normal idle (80 MHz).
  // If currently boosted, the boost timeout will return to idle
  // instead of low-power.
  void clearLowPower() {
    _lowPower = false;
    if (!_boosted) {
      setCpuFrequencyMhz(CPU_FREQ_IDLE);
      MESH_DEBUG_PRINTLN("CPU power: idle at %d MHz (low-power cleared)", CPU_FREQ_IDLE);
    }
    // If boosted, the loop() timeout will drop to idle as normal
#if defined(MECK_LOCK_PM)
    updatePm();
#endif
  }

  bool isBoosted() const { return _boosted; }
  bool isLowPower() const { return _lowPower; }
  uint32_t getFrequencyMHz() const { return getCpuFrequencyMhz(); }

#if defined(MECK_LOCK_PM)
  // Called every loop pass by main.cpp. True only while the screen is locked
  // and nothing that needs a steady clock or a serial port is on (lights,
  // GPS, modem, WiFi).
  void setLockPmAllowed(bool allowed) {
    _pmAllowed = allowed;
    updatePm();
  }
#endif

private:
  bool _boosted;
  bool _lowPower;
  unsigned long _boost_started;

#if defined(MECK_LOCK_PM)
  bool _pmAllowed = false;
  bool _pmEngaged = false;

  void pmConfigure(int max_mhz, int min_mhz, bool light_sleep) {
    esp_pm_config_esp32s3_t cfg;
    cfg.max_freq_mhz = max_mhz;
    cfg.min_freq_mhz = min_mhz;
    cfg.light_sleep_enable = light_sleep;
    esp_pm_configure(&cfg);
  }

  // Power management is engaged only while locked, not boosted, and allowed.
  void updatePm() {
    bool want = _lowPower && !_boosted && _pmAllowed;
    if (want == _pmEngaged) return;
    _pmEngaged = want;
    if (want) {
      // Code keeps running at the lock-screen speed; the clock drops (and the
      // chip may sleep) only while every task is resting.
      setCpuFrequencyMhz(CPU_FREQ_LOW_POWER);
      pmConfigure(CPU_FREQ_LOW_POWER, MECK_LOCK_MIN_MHZ, MECK_LOCK_LS);
    } else {
      // Park power management with all speeds equal so it never moves the
      // clock, then set the speed the code above expects.
      int f = _boosted ? CPU_FREQ_BOOST : (_lowPower ? CPU_FREQ_LOW_POWER : CPU_FREQ_IDLE);
      pmConfigure(f, f, false);
      setCpuFrequencyMhz(f);
    }
  }

#if defined(MECK_LOCK_LIGHT_SLEEP)
  // Same rule as IoTThinks' PowerSaving::updateUsbPowerLocks(): no light sleep
  // while a computer is connected to the built-in USB serial port, and for
  // 5 seconds after it goes. Light sleep stops that port.
  esp_pm_lock_handle_t _usbLock = NULL;
  bool _usbHeld = false;
  bool _usbSeen = false;
  unsigned long _usbLastSeen = 0;

  void updateUsbLock() {
  #if ARDUINO_USB_CDC_ON_BOOT == 1 && ARDUINO_USB_MODE == 1
    if (_usbLock == NULL) {
      if (esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "usb_no_ls", &_usbLock) != ESP_OK) {
        _usbLock = NULL;
        return;
      }
    }
    unsigned long now = millis();
    if (Serial.isPlugged()) {
      _usbLastSeen = now;
      _usbSeen = true;
    }
    bool connected = _usbSeen && (now - _usbLastSeen < 5000UL);
    if (connected && !_usbHeld) {
      esp_pm_lock_acquire(_usbLock);
      _usbHeld = true;
    } else if (!connected && _usbHeld) {
      esp_pm_lock_release(_usbLock);
      _usbHeld = false;
    }
  #endif
  }
#endif
#endif
};

#endif // ESP32