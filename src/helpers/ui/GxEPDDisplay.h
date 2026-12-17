#pragma once

#include <SPI.h>
#include <Wire.h>

#define ENABLE_GxEPD2_GFX 0

#include <GxEPD2_BW.h>
#include <GxEPD2_3C.h>
#include <GxEPD2_4C.h>
#include <GxEPD2_7C.h>

// Experiment: swap the library's GDEQ031T10 driver for the vendored copy that
// runs partial refreshes on a register waveform (see GxEPD2_310_GDEQ031T10_FAST.h).
// Enabled only by the meck_max_ble_fastlut build environment.
#ifdef EINK_FASTLUT_EXPERIMENT
#include "GxEPD2_310_GDEQ031T10_FAST.h"
#undef EINK_DISPLAY_MODEL
#define EINK_DISPLAY_MODEL GxEPD2_310_GDEQ031T10_FAST
#endif
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSans18pt7b.h>

// Meck custom font styles (Noto Sans, Montserrat)
// Define HAS_MECK_FONTS in platformio.ini build_flags for platforms with
// enough flash to carry the extra font data (~50KB for 8b Latin Extended).
#ifdef HAS_MECK_FONTS
#include "MeckFonts.h"
#endif

// Inline CRC32 for frame change detection (replaces bakercp/CRC32
// to avoid naming collision with PNGdec's bundled CRC32.h)
class FrameCRC32 {
  uint32_t _crc = 0xFFFFFFFF;
public:
  void reset() { _crc = 0xFFFFFFFF; }
  template<typename T> void update(T val) {
    const uint8_t* p = (const uint8_t*)&val;
    for (size_t i = 0; i < sizeof(T); i++) {
      _crc ^= p[i];
      for (int b = 0; b < 8; b++)
        _crc = (_crc >> 1) ^ (0xEDB88320 & -(int32_t)(_crc & 1));
    }
  }
  template<typename T> void update(const T* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < len * sizeof(T); i++) {
      _crc ^= p[i];
      for (int b = 0; b < 8; b++)
        _crc = (_crc >> 1) ^ (0xEDB88320 & -(int32_t)(_crc & 1));
    }
  }
  uint32_t finalize() { return _crc ^ 0xFFFFFFFF; }
};

#include "DisplayDriver.h"

class GxEPDDisplay : public DisplayDriver {

#if defined(EINK_DISPLAY_MODEL)
  GxEPD2_BW<EINK_DISPLAY_MODEL, EINK_DISPLAY_MODEL::HEIGHT> display;
  const float scale_x  = EINK_SCALE_X; 
  const float scale_y  = EINK_SCALE_Y;
  const float offset_x = EINK_X_OFFSET;
  const float offset_y = EINK_Y_OFFSET;
#else
  GxEPD2_BW<GxEPD2_150_BN, 200> display;
  const float scale_x  = 1.5625f;
  const float scale_y  = 1.5625f;
  const float offset_x = 0;
  const float offset_y = 10;
#endif
  bool _init = false;
  bool _isOn = false;
  bool _darkMode = false;
  uint16_t _curr_color;
  FrameCRC32 display_crc;
  int last_display_crc_value = 0;
  const GFXfont* _currentFont = nullptr;  // Track for UTF-8 rendering
  bool _fullNext = false;                 // Next endFrame() does a full refresh
  bool _windowNext = false;               // Next endFrame() refreshes only a window
  int16_t _wx = 0, _wy = 0, _ww = 0, _wh = 0;   // that window, physical pixels
  uint8_t _currentTextScale = 1;          // Track glyph scale factor

  // Render one glyph from the current 8b font at the display's cursor position
  void drawGlyphAtCursor(uint16_t cp);

  // Helpers for drawRoundRectShadedRaw: 1px rounded outline rasteriser
  // (physical coords) and dither-masked pixel plot
  void plotRoundOutline(int px, int py, int pw, int ph, int pr, uint8_t shade, uint16_t color);
  void plotShadedPixel(int px, int py, uint8_t shade, uint16_t color);

public:
// Virtual canvas dimensions — default 128×128 (MeshCore standard).
// Override for displays where physical resolution / scale < 128.
#ifndef EINK_VIRTUAL_W
  #define EINK_VIRTUAL_W 128
#endif
#ifndef EINK_VIRTUAL_H
  #define EINK_VIRTUAL_H 128
#endif
#if defined(EINK_DISPLAY_MODEL)
  GxEPDDisplay() : DisplayDriver(EINK_VIRTUAL_W, EINK_VIRTUAL_H), display(EINK_DISPLAY_MODEL(PIN_DISPLAY_CS, PIN_DISPLAY_DC, PIN_DISPLAY_RST, PIN_DISPLAY_BUSY)) {}
#else
  GxEPDDisplay() : DisplayDriver(EINK_VIRTUAL_W, EINK_VIRTUAL_H), display(GxEPD2_150_BN(DISP_CS, DISP_DC, DISP_RST, DISP_BUSY)) {}
#endif

  bool begin();

  bool isOn() override {return _isOn;};
  void turnOn() override;
  void turnOff() override;

  // Dark mode — inverts background/foreground for e-ink
  bool isDarkMode() const { return _darkMode; }
  void setDarkMode(bool on) { _darkMode = on; }

  void clear() override;
  void startFrame(Color bkg = DARK) override;
  void setTextSize(int sz) override;
  void setColor(Color c) override;
  void setCursor(int x, int y) override;
  void print(const char* str) override;
  void fillRect(int x, int y, int w, int h) override;
  void drawRect(int x, int y, int w, int h) override;
  void drawXbm(int x, int y, const uint8_t* bits, int w, int h) override;
  uint16_t getTextWidth(const char* str) override;
  void endFrame() override;
  void translateUTF8ToBlocks(char* dest, const char* src, size_t dest_size) override;

  // --- Raw pixel access for MapScreen (bypasses scaling) ---
  void drawPixelRaw(int16_t x, int16_t y, uint16_t color) {
    display.drawPixel(x, y, color);
  }
  int16_t rawWidth()  { return display.width(); }
  int16_t rawHeight() { return display.height(); }

  // Draw text at raw (unscaled) physical coordinates using built-in 5x7 font
  void drawTextRaw(int16_t x, int16_t y, const char* text, uint16_t color) {
    display.setFont(NULL);          // Built-in 5x7 font
    display.setTextSize(1);
    display.setTextColor(color);
    display.setCursor(x, y);
    display.print(text);
  }

  // --- Raw (physical-pixel) tile-grid helpers for the MAX home screen ---
  // Foreground colour respecting dark mode (raw draws bypass setColor mapping)
  uint16_t rawFgColor() const { return _darkMode ? GxEPD_WHITE : GxEPD_BLACK; }
  // 1:1 MSB-first bitmap draw, no virtual block scaling
  void drawXbmRaw(int16_t x, int16_t y, const uint8_t* bits, int w, int h, uint16_t color);
  // The same bitmap at double size (2x2 pixels per bit)
  void drawXbmRaw2x(int16_t x, int16_t y, const uint8_t* bits, int w, int h, uint16_t color);
  // Rounded-rect border band, `thickness` px wide, with 1-bit dither shading:
  // shade 0 = solid, 1 = dark grey (~75%), 2 = light grey (50% checker)
  void drawRoundRectShadedRaw(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint8_t thickness, uint8_t shade, uint16_t color);
  // drawTextRaw plus frame-CRC tracking so changed text triggers a refresh
  void drawTextRawTracked(int16_t x, int16_t y, const char* text, uint16_t color);
  // Style-honouring raw text: Classic uses the built-in 5x7, Noto/Montserrat
  // use their 7pt faces. `yTop` is the top of the text box (custom GFX fonts
  // position by baseline internally; this compensates). CRC tracked.
  int16_t measureTextRawStyled(const char* text);
  void drawTextRawStyled(int16_t x, int16_t yTop, const char* text, uint16_t color);
  // Raw text in the 9pt body face of the chosen font style (text size 1).
  // `baseline` is the line the letters stand on. measure returns how far the
  // text reaches to the right of x.
  int16_t measureTextRawBody(const char* text);
  void drawTextRawBody(int16_t x, int16_t baseline, const char* text, uint16_t color);

  // Force endFrame() to push to display even if CRC unchanged
  // (needed because drawPixelRaw bypasses CRC tracking)
  void invalidateFrameCRC() { last_display_crc_value = 0; }

  // Make the next endFrame() a full refresh (the black/white flash) instead
  // of a partial one, regardless of whether the frame changed. Clears the
  // residue that builds up over many partial refreshes. The Game Boy
  // emulator requests one when a game quits and periodically during play.
  void requestFullRefresh() { _fullNext = true; }

  // Make the next endFrame() push and refresh only the given window of the
  // panel (physical pixels; x and w are rounded out to byte boundaries by
  // the driver), regardless of whether the frame changed. A pending full
  // refresh takes precedence. The Game Boy emulator uses it for the game
  // picture so the panel only has to refresh 216 of its 320 lines.
  void requestWindowRefresh(int16_t x, int16_t y, int16_t w, int16_t h) {
    _windowNext = true;
    _wx = x; _wy = y; _ww = w; _wh = h;
  }

  // Fast-waveform builds: choose the partial-refresh waveform (fast register
  // LUT, or the factory OTP one while a dithered game picture is showing),
  // and read how many fast partials have run since the last full refresh.
  // No-ops on builds using the library driver.
  void setFastWaveform(bool on) {
#ifdef EINK_FASTLUT_EXPERIMENT
    display.epd2.setFastWaveform(on);
    if (!on) {
      // Switching back to the factory waveform: put the panel through a
      // hardware reset first. hibernate() powers it down and deep-sleeps
      // it; the next refresh re-initialises it via the reset pin, which
      // returns every register -- the five LUTs the fast mode loaded
      // included -- to power-on defaults. Tests whether register-LUT
      // residue is what ghosts moving sprites under the factory waveform.
      display.hibernate();
    }
#else
    (void)on;
#endif
  }
  uint16_t fastPartialsSinceFull() const {
#ifdef EINK_FASTLUT_EXPERIMENT
    return display.epd2.fastPartialsSinceFull();
#else
    return 0;
#endif
  }

  // Run a function repeatedly while the panel is busy refreshing: GxEPD2 calls
  // it in place of its 1 ms sleep inside the busy wait, on the calling task.
  // The Game Boy emulator uses it to keep polling the keyboard through the
  // ~650 ms partial refresh. Pass NULL to remove.
  void setBusyCallback(void (*cb)(const void*), const void* param = 0) {
    display.epd2.setBusyCallback(cb, param);
  }
};

