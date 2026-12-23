#pragma once
#include <Arduino.h>
#include "MyMesh.h"

// The repeater's own screen: home, and a few settings that are set on the device
class RepeaterUI {
  enum Screen : uint8_t { HOME, SETTINGS, EDIT_NAME, EDIT_PASSWORD, PRESETS } _screen = HOME;
  int _sel = 0;
  int _armed = -1;                // a row that has to be chosen twice
  char _text[32];
  char _say[80];                  // result of the last setting
  bool _dirty = true, _touching = false;
  unsigned long _changedAt = 0, _drawnAt = 0, _touchAt = 0, _lifted = 0;

  void open(Screen s, int sel = 0);
  void dirty() { _dirty = true; _changedAt = millis(); }
  void choose();
  void key(char c);
  void tap(int x, int y);
  void draw();
  void drawHeader();
  void drawHome();
  void drawSettings();
  void drawEdit();
  void drawPresets();
  bool confirmed(int row, const char* ask);
  void turnOff(bool full);
  void keepConfig();
  int  matchingPreset() const;
public:
  void begin();                   // after display.begin()
  void message(const char* text, const char* more = ""); // whole screen, straight away
  void loop();
};
void applyPreset(int i);
