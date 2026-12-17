#pragma once

// =============================================================================
// SMSScreen - SMS & Phone UI for T-Deck Pro (4G variant)
//
// Sub-views:
//   APP_MENU      — landing screen: choose Phone or SMS Inbox
//   INBOX         — list of conversations (names resolved via SMSContacts)
//   CONVERSATION  — messages for a selected contact, scrollable
//   COMPOSE       — text input for new SMS
//   CONTACTS      — browsable contacts list, pick to compose or call
//   EDIT_CONTACT  — add or edit a contact name for a phone number
//   PHONE_DIALER  — enter arbitrary phone number and call
//   DIALING_OUT   — outgoing call in progress (waiting for answer)
//   INCOMING_CALL — incoming call ringing (answer or reject)
//   IN_CALL       — active voice call with timer, DTMF, volume
//
// Navigation mirrors ChannelScreen conventions:
//   W/S: scroll     Enter: select/send    C: compose new/reply
//   Sh+Del: back      Sh+Del: cancel compose
//   D: contacts (from inbox)
//   A: add/edit contact (from conversation)
//   F: call (from conversation, contacts, or phone dialer)
//
// Guard: HAS_4G_MODEM
// =============================================================================

#ifdef HAS_4G_MODEM

#ifndef SMS_SCREEN_H
#define SMS_SCREEN_H

#include <helpers/ui/UIScreen.h>
#include <helpers/ui/DisplayDriver.h>
#include "MeckLang.h"
#include <time.h>
#include "ModemManager.h"
#include "SMSStore.h"
#include "SMSContacts.h"
#include "../NodePrefs.h"

// Limits
#define SMS_INBOX_PAGE_SIZE     4
#define SMS_MSG_PAGE_SIZE      30
#define SMS_COMPOSE_MAX       160

class UITask;   // forward declaration

class SMSScreen : public UIScreen {
public:
  enum SubView { APP_MENU, INBOX, CONVERSATION, COMPOSE, CONTACTS, EDIT_CONTACT, PHONE_DIALER,
                 DIALING_OUT, INCOMING_CALL, IN_CALL, CALL_LOG, CONTACT_PAGE };

private:
  UITask* _task;
  NodePrefs* _prefs;
  SubView _view;

  // App menu state
  int _menuCursor;  // 0 = Dial, 1 = SMS Inbox, 2 = Call Log

  // Call log state
  CallLogRecord _callLog[SMS_CALLLOG_MAX];
  int  _callLogCount;
  int  _callLogCursor;
  int  _callLogScrollTop;
  int  _unseenMissed;      // Missed calls not yet viewed in the log (menu badge)
  bool _callWasIncoming;   // Direction of the active/last call, for log entries

  // Inbox state
  SMSConversation _conversations[SMS_MAX_CONVERSATIONS];
  int  _convCount;
  int  _inboxCursor;
  int  _inboxScrollTop;

  // Conversation state
  char  _activePhone[SMS_PHONE_LEN];
  SMSMessage _msgs[SMS_MSG_PAGE_SIZE];
  int  _msgCount;
  int  _msgScrollPos;

  // Compose state
  char _composeBuf[SMS_COMPOSE_MAX + 1];
  int  _composePos;
  char _composePhone[SMS_PHONE_LEN];
  bool _composeNewConversation;

  // Phone input state (for new conversation and phone dialer)
  char _phoneInputBuf[SMS_PHONE_LEN];
  int  _phoneInputPos;
  bool _enteringPhone;

  // Contacts list state
  int _contactsCursor;
  int _contactsScrollTop;
  SubView _contactsReturnView;  // where Q returns to from the contacts list

  // Contact page (view / add / edit a single contact)
  char _cpName[SMS_CONTACT_NAME_LEN];
  char _cpPhone[SMS_PHONE_LEN];
  char _cpOrigPhone[SMS_PHONE_LEN];  // key before an edit, for rename
  int  _cpCursor;               // 0 = Name, 1 = Number, 2 = Save
  bool _cpIsNew;
  bool _cpEditing;              // true = typing into the selected field
  char _cpEditBuf[SMS_CONTACT_NAME_LEN];
  int  _cpEditPos;
  bool _cpNeedNumber;           // set when Save is pressed with no number

  // Edit contact state
  char _editPhone[SMS_PHONE_LEN];
  char _editNameBuf[SMS_CONTACT_NAME_LEN];
  int  _editNamePos;
  bool _editIsNew;              // true = adding new, false = editing existing
  SubView _editReturnView;      // where to return after save/cancel

  // Voice call UI state
  char _callPhone[SMS_PHONE_LEN];   // Phone number for active call
  SubView _callReturnView;          // View to return to after call ends
  unsigned long _callConnectTime;   // millis() when call connected (UI timer)
  uint8_t _callVolume;              // Current speaker volume (0-5)
  uint8_t _callDotAnim;            // Animation frame for dialing dots

  // Refresh debounce
  bool _needsRefresh;
  unsigned long _lastRefresh;
  static const unsigned long REFRESH_INTERVAL = 600;

  // SD ready flag
  bool _sdReady;

  // Reload helpers
  void refreshCallLog() {
    _callLogCount = smsStore.loadCallLog(_callLog, SMS_CALLLOG_MAX);
    _unseenMissed = 0;
    for (int i = 0; i < _callLogCount; i++) {
      if (_callLog[i].type == CALL_LOG_MISSED && _callLog[i].seen == 0) _unseenMissed++;
    }
  }

  void refreshInbox() {
    _convCount = smsStore.loadConversations(_conversations, SMS_MAX_CONVERSATIONS);
  }

  void refreshConversation() {
    _msgCount = smsStore.loadMessages(_activePhone, _msgs, SMS_MSG_PAGE_SIZE);
    // Scroll to bottom (newest messages are at end now, chat-style)
    _msgScrollPos = (_msgCount > 3) ? _msgCount - 3 : 0;
  }

public:
  SMSScreen(UITask* task, NodePrefs* prefs = nullptr)
    : _task(task), _prefs(prefs), _view(APP_MENU)
    , _menuCursor(0)
    , _convCount(0), _inboxCursor(0), _inboxScrollTop(0)
    , _msgCount(0), _msgScrollPos(0)
    , _composePos(0), _composeNewConversation(false)
    , _phoneInputPos(0), _enteringPhone(false)
    , _contactsCursor(0), _contactsScrollTop(0), _contactsReturnView(INBOX)
    , _cpCursor(0), _cpIsNew(false), _cpEditing(false), _cpEditPos(0)
    , _cpNeedNumber(false)
    , _editNamePos(0), _editIsNew(false), _editReturnView(INBOX)
    , _callReturnView(APP_MENU), _callConnectTime(0), _callVolume(3), _callDotAnim(0)
    , _callLogCount(0), _callLogCursor(0), _callLogScrollTop(0), _unseenMissed(0)
    , _callWasIncoming(false)
    , _needsRefresh(false), _lastRefresh(0)
    , _sdReady(false)
  {
    memset(_composeBuf, 0, sizeof(_composeBuf));
    memset(_composePhone, 0, sizeof(_composePhone));
    memset(_phoneInputBuf, 0, sizeof(_phoneInputBuf));
    memset(_activePhone, 0, sizeof(_activePhone));
    memset(_cpName, 0, sizeof(_cpName));
    memset(_cpPhone, 0, sizeof(_cpPhone));
    memset(_cpOrigPhone, 0, sizeof(_cpOrigPhone));
    memset(_cpEditBuf, 0, sizeof(_cpEditBuf));
    memset(_editPhone, 0, sizeof(_editPhone));
    memset(_editNameBuf, 0, sizeof(_editNameBuf));
    memset(_callPhone, 0, sizeof(_callPhone));
  }

  void setSDReady(bool ready) {
    _sdReady = ready;
    if (_sdReady) {
      // Load unread/unseen state now so the lock screen shows the right
      // counts before the phone screen has ever been opened
      refreshInbox();
      refreshCallLog();
    }
  }

  // Live counts for the lock screen badge. Both clear only when the relevant
  // conversation or the call log is actually opened.
  int getUnreadSmsCount() const {
    int n = 0;
    for (int i = 0; i < _convCount; i++) n += _conversations[i].unreadCount;
    return n;
  }
  int getUnseenMissedCount() const { return _unseenMissed; }

  void activate() {
    _view = APP_MENU;
    _menuCursor = 0;
    if (_sdReady) {
      refreshInbox();
      refreshCallLog();
    }
  }

  SubView getSubView() const { return _view; }
  bool isComposing() const { return _view == COMPOSE; }
  bool isEnteringPhone() const { return _enteringPhone || _view == PHONE_DIALER; }
  bool isInCallView() const {
    return _view == DIALING_OUT || _view == INCOMING_CALL || _view == IN_CALL;
  }

  // Transition to dialing screen — used by all dial callsites
  void startCall(const char* phone) {
    strncpy(_callPhone, phone, SMS_PHONE_LEN - 1);
    _callPhone[SMS_PHONE_LEN - 1] = '\0';
    _callReturnView = _view;
    _callConnectTime = 0;
    _callVolume = 3;
    _callDotAnim = 0;
    _callWasIncoming = false;
    _view = DIALING_OUT;
    modemManager.dialCall(phone);
  }

  // Handle call events from modem (incoming, connected, ended, etc.)
  void onCallEvent(const CallEvent& evt) {
    switch (evt.type) {
      case CallEventType::INCOMING:
        Serial.printf("[SMSScreen] Incoming call from %s\n", evt.phone);
        strncpy(_callPhone, evt.phone, SMS_PHONE_LEN - 1);
        _callPhone[SMS_PHONE_LEN - 1] = '\0';
        _callConnectTime = 0;
        _callVolume = 3;
        _callWasIncoming = true;
        if (!isInCallView()) {
          _callReturnView = _view;
        }
        _view = INCOMING_CALL;
        _needsRefresh = true;
        break;

      case CallEventType::CONNECTED:
        Serial.printf("[SMSScreen] Call connected: %s\n", evt.phone);
        _callConnectTime = millis();
        _view = IN_CALL;
        _needsRefresh = true;
        break;

      case CallEventType::ENDED:
        Serial.printf("[SMSScreen] Call ended (%lus)\n", (unsigned long)evt.duration);
        if (_sdReady) {
          smsStore.appendCallLog(_callWasIncoming ? CALL_LOG_INCOMING : CALL_LOG_OUTGOING,
                                 evt.phone, evt.duration, (uint32_t)time(nullptr));
        }
        if (_view == IN_CALL || _view == DIALING_OUT) {
          // Remote hangup or network drop — return to previous view
          // "Call Ended" alert is shown by main.cpp via showAlert()
          _view = _callReturnView;
        }
        _callPhone[0] = '\0';
        _callConnectTime = 0;
        if (_view == CALL_LOG && _sdReady) refreshCallLog();
        _needsRefresh = true;
        break;

      case CallEventType::MISSED:
        Serial.printf("[SMSScreen] Missed call from %s\n", evt.phone);
        if (_sdReady) {
          smsStore.appendCallLog(CALL_LOG_MISSED, evt.phone, 0, (uint32_t)time(nullptr));
        }
        _view = _callReturnView;
        _callPhone[0] = '\0';
        _callConnectTime = 0;
        if (_sdReady) refreshCallLog();
        _needsRefresh = true;
        break;

      case CallEventType::BUSY:
        Serial.printf("[SMSScreen] Busy: %s\n", evt.phone);
        if (_sdReady) {
          smsStore.appendCallLog(CALL_LOG_OUTGOING, evt.phone, 0, (uint32_t)time(nullptr));
        }
        _view = _callReturnView;
        _callPhone[0] = '\0';
        if (_view == CALL_LOG && _sdReady) refreshCallLog();
        _needsRefresh = true;
        break;

      case CallEventType::NO_ANSWER:
        Serial.printf("[SMSScreen] No answer: %s\n", evt.phone);
        if (_sdReady) {
          smsStore.appendCallLog(CALL_LOG_OUTGOING, evt.phone, 0, (uint32_t)time(nullptr));
        }
        _view = _callReturnView;
        _callPhone[0] = '\0';
        if (_view == CALL_LOG && _sdReady) refreshCallLog();
        _needsRefresh = true;
        break;

      case CallEventType::DIAL_FAILED:
        Serial.printf("[SMSScreen] Dial failed: %s\n", evt.phone);
        _view = _callReturnView;
        _callPhone[0] = '\0';
        _needsRefresh = true;
        break;
    }
  }

  // Called from main loop when an SMS arrives (saves to store + refreshes)
  void onIncomingSMS(const char* phone, const char* body, uint32_t timestamp) {
    if (_sdReady) {
      smsStore.saveMessage(phone, body, false, timestamp);
    }
    if (_view == CONVERSATION && strcmp(_activePhone, phone) == 0) {
      smsStore.markConversationRead(_activePhone);
      refreshConversation();
    }
    // Refresh regardless of the current view so the unread total stays
    // correct for the lock screen badge
    if (_sdReady) refreshInbox();
    _needsRefresh = true;
  }

  // =========================================================================
  // Signal strength indicator (top-right corner)
  // =========================================================================

  int renderSignalIndicator(DisplayDriver& display, int startX, int topY) {
    ModemState ms = modemManager.getState();
    int bars = modemManager.getSignalBars();

    // Draw signal bars (4 bars, increasing height)
    int barWidth = 3;
    int barGap = 2;
    int maxBarH = 10;
    int totalWidth = 4 * barWidth + 3 * barGap;
    int x = startX - totalWidth;
    int iconWidth = totalWidth;

    for (int b = 0; b < 4; b++) {
      int barH = 3 + b * 2;
      int barY = topY + (maxBarH - barH);
      if (b < bars) {
        display.setColor(DisplayDriver::LIGHT);
      } else {
        display.setColor(DisplayDriver::DARK);
      }
      display.fillRect(x, barY, barWidth, barH);
      x += barWidth + barGap;
    }

    // Show modem state text if not ready
    if (ms != ModemState::READY && ms != ModemState::SENDING_SMS) {
      display.setTextSize(_prefs->smallTextSize());
      display.setColor(DisplayDriver::YELLOW);
      const char* label = ModemManager::stateToString(ms);
      uint16_t labelW = display.getTextWidth(label);
      display.setCursor(startX - totalWidth - labelW - 2, topY - 3);
      display.print(label);
      display.setTextSize(1);
      return iconWidth + labelW + 2;
    }

    return iconWidth;
  }

  // =========================================================================
  // RENDER
  // =========================================================================

  int render(DisplayDriver& display) override {
    _lastRefresh = millis();

    switch (_view) {
      case APP_MENU:      return renderAppMenu(display);
      case CALL_LOG:      return renderCallLog(display);
      case CONTACT_PAGE:  return renderContactPage(display);
      case INBOX:         return renderInbox(display);
      case CONVERSATION:  return renderConversation(display);
      case COMPOSE:       return renderCompose(display);
      case CONTACTS:      return renderContacts(display);
      case EDIT_CONTACT:  return renderEditContact(display);
      case PHONE_DIALER:  return renderPhoneDialer(display);
      case DIALING_OUT:   return renderDialingOut(display);
      case INCOMING_CALL: return renderIncomingCall(display);
      case IN_CALL:       return renderInCall(display);
    }
    return 1000;
  }

  // ---- App menu (landing screen) ----
  int renderAppMenu(DisplayDriver& display) {
    // Header
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(MECK_TR("Phone & SMS", "T\xC3\xA9l\xC3\xA9phone et SMS"));

    // Signal strength at top-right
    renderSignalIndicator(display, display.width() - 2, 0);

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, display.width(), 1);

    // Menu items
    display.setTextSize(1);
    int y = 24;
    int lineHeight = 16;

    // Item 0: Phone
    display.setCursor(4, y);
    display.setColor(_menuCursor == 0 ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
    if (_menuCursor == 0) display.print("> ");
    else display.print("  ");
    display.print(MECK_TR("Dial", "Composer"));

    y += lineHeight;

    // Item 1: Call Log
    display.setCursor(4, y);
    display.setColor(_menuCursor == 1 ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
    if (_menuCursor == 1) display.print("> ");
    else display.print("  ");
    display.print(MECK_TR("Call Log", "Journal d'appels"));

    // Show unseen missed-call count (hidden when there are none)
    if (_unseenMissed > 0) {
      char countHint[12];
      snprintf(countHint, sizeof(countHint), " [%d]", _unseenMissed);
      display.setColor(DisplayDriver::LIGHT);
      display.print(countHint);
    }

    y += lineHeight;

    // Item 2: Contacts
    display.setCursor(4, y);
    display.setColor(_menuCursor == 2 ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
    if (_menuCursor == 2) display.print("> ");
    else display.print("  ");
    display.print("Contacts");

    y += lineHeight;

    // Item 3: SMS Inbox
    display.setCursor(4, y);
    display.setColor(_menuCursor == 3 ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
    if (_menuCursor == 3) display.print("> ");
    else display.print("  ");
    display.print(MECK_TR("SMS Inbox", "SMS re\xC3\xA7us"));

    // Show unread count hint (hidden when there are none)
    int unread = 0;
    for (int i = 0; i < _convCount; i++) unread += _conversations[i].unreadCount;
    if (unread > 0) {
      char countHint[12];
      snprintf(countHint, sizeof(countHint), " [%d]", unread);
      display.setColor(DisplayDriver::LIGHT);
      display.print(countHint);
    }

    // Modem status indicator 
    ModemState ms = modemManager.getState();
    display.setTextSize(_prefs->smallTextSize());
    display.setCursor(4, y + lineHeight + 8);
    if (ms == ModemState::OFF || ms == ModemState::POWERING_ON || 
        ms == ModemState::INITIALIZING) {
      display.setColor(DisplayDriver::YELLOW);
      display.print(MECK_TR("Please wait...", "Veuillez patienter..."));
    } else if (ms == ModemState::ERROR) {
      display.setColor(DisplayDriver::YELLOW);
      char statBuf[40];
      snprintf(statBuf, sizeof(statBuf), MECK_TR("Modem: %s", "Modem : %s"), ModemManager::stateToString(ms));
      display.print(statBuf);
    } else if (ms == ModemState::REGISTERING || ms == ModemState::READY || 
               ms == ModemState::SENDING_SMS) {
      display.setColor(DisplayDriver::GREEN);
      display.print(MECK_TR("Ready!", "Pr\xC3\xAAt !"));
    }
    display.setTextSize(1);

    // Footer
    display.setTextSize(1);
    int footerY = display.height() - 12;
    display.drawRect(0, footerY - 2, display.width(), 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    display.print(MECK_TR("Q:Back", "Q:Retour"));
    const char* rt = MECK_TR("Ent:Open", "Ent:Ouvrir");
    display.setCursor(display.width() - display.getTextWidth(rt) - 6, footerY);
    display.print(rt);

    if (ms != ModemState::READY && ms != ModemState::SENDING_SMS) {
      return 1000;
    }
    return 5000;
  }

  // ---- Phone dialer with touch numpad ----

  // Numpad layout constants — computed dynamically from display dimensions
  static const int NUMPAD_ROWS   = 5;
  static const int NUMPAD_COLS   = 3;

  // Button labels: [row][col]
  const char* numpadLabel(int row, int col) const {
    static const char* labels[5][3] = {
      {"1", "2", "3"},
      {"4", "5", "6"},
      {"7", "8", "9"},
      {"*", "0", "#"},
      {"+", "DEL", "CALL"}
    };
    static const char* labels_fr[5][3] = {
      {"1", "2", "3"},
      {"4", "5", "6"},
      {"7", "8", "9"},
      {"*", "0", "#"},
      {"+", "EFF", "APPEL"}
    };
    return MECK_TR(labels[row][col], labels_fr[row][col]);
  }

  // Button character values: '\b' = backspace, '\r' = call
  char numpadChar(int row, int col) const {
    static const char chars[5][3] = {
      {'1', '2', '3'},
      {'4', '5', '6'},
      {'7', '8', '9'},
      {'*', '0', '#'},
      {'+', '\b', '\r'}
    };
    return chars[row][col];
  }

  int renderPhoneDialer(DisplayDriver& display) {
    int W = display.width();
    int H = display.height();

    // Layout regions (dynamic based on display size)
    int headerH    = 12;
    int phoneFieldH = 14;
    int footerH    = 12;
    int numpadTop  = headerH + phoneFieldH;
    int numpadH    = H - numpadTop - footerH;
    int rowH       = numpadH / NUMPAD_ROWS;
    int colW       = W / NUMPAD_COLS;

    // Header
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(MECK_TR("Dial Number", "Composer un num\xC3\xA9ro"));

    // Signal strength at top-right
    renderSignalIndicator(display, W - 2, 0);

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, headerH - 1, W, 1);

    // Phone number field
    display.setTextSize(1);
    display.setColor(DisplayDriver::LIGHT);
    display.setCursor(2, headerH + 2);
    if (_phoneInputPos > 0) {
      display.print(_phoneInputBuf);
    }
    display.print("_");

    // Separator above numpad
    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, numpadTop - 1, W, 1);

    // Draw numpad grid
    for (int row = 0; row < NUMPAD_ROWS; row++) {
      int y = numpadTop + row * rowH;

      // Row separator
      if (row > 0) {
        display.setColor(DisplayDriver::DARK);
        display.drawRect(0, y, W, 1);
      }

      for (int col = 0; col < NUMPAD_COLS; col++) {
        int x = col * colW;

        // Column separator
        if (col > 0) {
          display.setColor(DisplayDriver::DARK);
          display.drawRect(x, y, 1, rowH);
        }

        // Button label - centered in cell
        const char* label = numpadLabel(row, col);
        bool isAction = (row == 4);  // Bottom row has action buttons

        if (isAction) {
          display.setTextSize(_prefs->smallTextSize());
          if (col == 2 && _phoneInputPos > 0) {
            display.setColor(DisplayDriver::GREEN);  // CALL
          } else if (col == 1) {
            display.setColor(DisplayDriver::YELLOW);  // DEL
          } else {
            display.setColor(DisplayDriver::LIGHT);
          }
        } else {
          display.setTextSize(1);
          display.setColor(DisplayDriver::LIGHT);
        }

        uint16_t textW = display.getTextWidth(label);
        int textH = isAction ? 7 : 8;
        int cx = x + (colW - textW) / 2;
        int cy = y + (rowH - textH) / 2;
        display.setCursor(cx, cy);
        display.print(label);
      }
    }

    // Footer
    display.setTextSize(1);
    int footerY = H - footerH;
    display.drawRect(0, footerY - 1, W, 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    display.print(MECK_TR("Sh+Del:Bk", "S+D:Ret"));
    if (_phoneInputPos > 0) {
      const char* rt = MECK_TR("Ent:Call", "Ent:Appel");
      display.setCursor(W - display.getTextWidth(rt) - 2, footerY);
      display.print(rt);
    } else {
      // Hint: letter keys type numbers directly
      display.setColor(DisplayDriver::DARK);
      const char* hint = "W-C=1-9";
      display.setCursor(W - display.getTextWidth(hint) - 2, footerY);
      display.print(hint);
    }

    return 2000;
  }

  // ---- Inbox ----
  // ---- Call log ----
  int renderCallLog(DisplayDriver& display) {
    // Header
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(MECK_TR("Call Log", "Journal d'appels"));

    // Signal strength at top-right
    renderSignalIndicator(display, display.width() - 2, 0);

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, display.width(), 1);

    if (_callLogCount == 0) {
      display.setTextSize(_prefs->smallTextSize());
      display.setColor(DisplayDriver::LIGHT);
      display.setCursor(0, 20);
      display.print(MECK_TR("No calls", "Aucun appel"));
      display.setTextSize(1);
    } else {
      display.setTextSize(_prefs->smallTextSize());
      int lineHeight = _prefs->smallLineH() + 1;
      int y = 14;

      int visibleCount = (display.height() - 14 - 14) / (lineHeight * 2 + 2);
      if (visibleCount < 1) visibleCount = 1;

      // Adjust scroll to keep cursor visible
      if (_callLogCursor < _callLogScrollTop) _callLogScrollTop = _callLogCursor;
      if (_callLogCursor >= _callLogScrollTop + visibleCount) {
        _callLogScrollTop = _callLogCursor - visibleCount + 1;
      }

      for (int vi = 0; vi < visibleCount && (_callLogScrollTop + vi) < _callLogCount; vi++) {
        int idx = _callLogScrollTop + vi;
        CallLogRecord& e = _callLog[idx];

        bool selected = (idx == _callLogCursor);

        // Resolve contact name (shows name if saved, phone otherwise)
        char dispName[SMS_CONTACT_NAME_LEN];
        if (e.phone[0]) {
          smsContacts.displayName(e.phone, dispName, sizeof(dispName));
        } else {
          strncpy(dispName, MECK_TR("Unknown", "Inconnu"), sizeof(dispName) - 1);
          dispName[sizeof(dispName) - 1] = '\0';
        }

        display.setCursor(0, y);
        display.setColor(selected ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
        if (selected) display.print("> ");
        display.print(dispName);
        y += lineHeight;

        // Detail line: type, duration for connected calls, local date/time
        const char* typeStr = (e.type == CALL_LOG_MISSED) ? MECK_TR("Missed", "Manqu\xC3\xA9")
                            : (e.type == CALL_LOG_INCOMING) ? MECK_TR("In", "Re\xC3\xA7u") : MECK_TR("Out", "\xC3\x89mis");
        int32_t local = (int32_t)e.timestamp + ((int32_t)_prefs->utc_offset_hours * 3600);
        time_t lt = (time_t)local;
        struct tm tmv;
        gmtime_r(&lt, &tmv);
        char detail[36];
        if (e.type != CALL_LOG_MISSED && e.duration > 0) {
          snprintf(detail, sizeof(detail), "%s %lu:%02lu  %02d/%02d %02d:%02d",
                   typeStr, (unsigned long)(e.duration / 60), (unsigned long)(e.duration % 60),
                   tmv.tm_mday, tmv.tm_mon + 1, tmv.tm_hour, tmv.tm_min);
        } else {
          snprintf(detail, sizeof(detail), "%s  %02d/%02d %02d:%02d",
                   typeStr, tmv.tm_mday, tmv.tm_mon + 1, tmv.tm_hour, tmv.tm_min);
        }
        display.setColor(DisplayDriver::LIGHT);
        display.setCursor(12, y);
        display.print(detail);
        y += lineHeight + 2;
      }
      display.setTextSize(1);
    }

    // Footer
    display.setTextSize(1);
    int footerY = display.height() - 12;
    display.drawRect(0, footerY - 2, display.width(), 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    display.print(MECK_TR("Q:Back", "Q:Ret"));
    const char* mid = MECK_TR("D:Del", "D:Suppr");
    display.setCursor((display.width() - display.getTextWidth(mid)) / 2, footerY);
    display.print(mid);
    const char* rt = MECK_TR("Ent:Dial", "Ent:Appel");
    display.setCursor(display.width() - display.getTextWidth(rt) - 2, footerY);
    display.print(rt);

    return 5000;
  }

  bool handleCallLogInput(char c) {
    switch (c) {
      case 'w': case 'W':
        if (_callLogCursor > 0) _callLogCursor--;
        return true;

      case 's': case 'S':
        if (_callLogCursor < _callLogCount - 1) _callLogCursor++;
        return true;

      case '\r':  // Enter - dial selected entry
        if (_callLogCount > 0 && _callLogCursor < _callLogCount
            && _callLog[_callLogCursor].phone[0]) {
          startCall(_callLog[_callLogCursor].phone);
        }
        return true;

      case 'd': case 'D':  // Delete selected entry
        if (_callLogCount > 0 && _callLogCursor < _callLogCount && _sdReady) {
          smsStore.deleteCallLogEntry(_callLogCursor);
          refreshCallLog();
          if (_callLogCursor >= _callLogCount && _callLogCursor > 0) _callLogCursor--;
        }
        return true;

      case 'q':
      case KEY_CANCEL:  // Back to app menu
        _view = APP_MENU;
        _menuCursor = 2;
        return true;

      default:
        return false;
    }
  }

  int renderInbox(DisplayDriver& display) {
    ModemState ms = modemManager.getState();

    // Header
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(MECK_TR("SMS Inbox", "SMS re\xC3\xA7us"));

    // Signal strength at top-right
    renderSignalIndicator(display, display.width() - 2, 0);

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, display.width(), 1);

    if (_convCount == 0) {
      display.setTextSize(_prefs->smallTextSize());
      display.setColor(DisplayDriver::LIGHT);
      display.setCursor(0, 20);
      display.print(MECK_TR("No conversations", "Aucune conversation"));
      display.setCursor(0, 32);
      display.print(MECK_TR("Press C for new SMS", "C pour un nouveau SMS"));

      if (ms != ModemState::READY) {
        display.setCursor(0, 48);
        display.setColor(DisplayDriver::YELLOW);
        char statBuf[40];
        snprintf(statBuf, sizeof(statBuf), MECK_TR("Modem: %s", "Modem : %s"), ModemManager::stateToString(ms));
        display.print(statBuf);
      }
      display.setTextSize(1);
    } else {
      display.setTextSize(_prefs->smallTextSize());
      int lineHeight = _prefs->smallLineH() + 1;
      int y = 14;

      int visibleCount = (display.height() - 14 - 14) / (lineHeight * 2 + 2);
      if (visibleCount < 1) visibleCount = 1;

      // Adjust scroll to keep cursor visible
      if (_inboxCursor < _inboxScrollTop) _inboxScrollTop = _inboxCursor;
      if (_inboxCursor >= _inboxScrollTop + visibleCount) {
        _inboxScrollTop = _inboxCursor - visibleCount + 1;
      }

      for (int vi = 0; vi < visibleCount && (_inboxScrollTop + vi) < _convCount; vi++) {
        int idx = _inboxScrollTop + vi;
        SMSConversation& c = _conversations[idx];
        if (!c.valid) continue;

        bool selected = (idx == _inboxCursor);

        // Resolve contact name (shows name if saved, phone otherwise)
        char dispName[SMS_CONTACT_NAME_LEN];
        smsContacts.displayName(c.phone, dispName, sizeof(dispName));

        display.setCursor(0, y);
        display.setColor(selected ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
        if (selected) display.print("> ");
        display.print(dispName);

        // Message count at right
        char countStr[8];
        snprintf(countStr, sizeof(countStr), "[%d]", c.messageCount);
        display.setCursor(display.width() - display.getTextWidth(countStr) - 2, y);
        display.print(countStr);

        y += lineHeight;

        // Preview (dimmer)
        display.setColor(DisplayDriver::LIGHT);
        display.setCursor(12, y);
        char prev[36];
        strncpy(prev, c.preview, 35);
        prev[35] = '\0';
        display.print(prev);
        y += lineHeight + 2;
      }
      display.setTextSize(1);
    }

    // Footer
    display.setTextSize(1);
    int footerY = display.height() - 12;
    display.drawRect(0, footerY - 2, display.width(), 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    display.print(MECK_TR("Q:Back", "Q:Ret"));
    const char* mid = "D:Contacts";
    display.setCursor((display.width() - display.getTextWidth(mid)) / 2, footerY);
    display.print(mid);
    const char* rt = MECK_TR("C:New", "C:\xC3\x89" "crire");
    display.setCursor(display.width() - display.getTextWidth(rt) - 2, footerY);
    display.print(rt);

    return 5000;
  }

  // ---- Conversation view ----
  int renderConversation(DisplayDriver& display) {
    // Header - show contact name if available, phone otherwise
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    char convTitle[SMS_CONTACT_NAME_LEN];
    smsContacts.displayName(_activePhone, convTitle, sizeof(convTitle));
    display.print(convTitle);

    // Signal icon
    renderSignalIndicator(display, display.width() - 2, 0);

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, display.width(), 1);

    if (_msgCount == 0) {
      display.setTextSize(_prefs->smallTextSize());
      display.setColor(DisplayDriver::LIGHT);
      display.setCursor(0, 25);
      display.print(MECK_TR("No messages", "Aucun message"));
      display.setTextSize(1);
    } else {
      display.setTextSize(_prefs->smallTextSize());
      int lineHeight = _prefs->smallLineH() + 1;
      int headerHeight = 14;
      int footerHeight = 14;

      // Estimate chars per line
      uint16_t testWidth = display.getTextWidth("MMMMMMMMMM");
      int charsPerLine = (testWidth > 0) ? (display.width() * 10) / testWidth : 20;
      if (charsPerLine < 12) charsPerLine = 12;
      if (charsPerLine > 40) charsPerLine = 40;

      int y = headerHeight;
      for (int i = _msgScrollPos;
           i < _msgCount && y < display.height() - footerHeight - lineHeight;
           i++) {
        SMSMessage& msg = _msgs[i];
        if (!msg.valid) continue;

        // Direction indicator
        display.setCursor(0, y);
        display.setColor(msg.isSent ? DisplayDriver::BLUE : DisplayDriver::YELLOW);

        // Time formatting (epoch-aware)
        char timeStr[16];
        time_t now = time(nullptr);
        bool haveEpoch = (now > 1700000000);        // system clock is set
        bool msgIsEpoch = (msg.timestamp > 1700000000); // msg has real timestamp

        if (haveEpoch && msgIsEpoch) {
          uint32_t age = (uint32_t)(now - msg.timestamp);
          if (age < 60)         snprintf(timeStr, sizeof(timeStr), "%lus", (unsigned long)age);
          else if (age < 3600)  snprintf(timeStr, sizeof(timeStr), MECK_TR("%lum", "%lumin"), (unsigned long)(age / 60));
          else if (age < 86400) snprintf(timeStr, sizeof(timeStr), "%luh", (unsigned long)(age / 3600));
          else                  snprintf(timeStr, sizeof(timeStr), MECK_TR("%lud", "%luj"), (unsigned long)(age / 86400));
        } else {
          strncpy(timeStr, "---", sizeof(timeStr));
        }

        char header[32];
        snprintf(header, sizeof(header), "%s %s",
                 msg.isSent ? ">>>" : "<<<", timeStr);
        display.print(header);
        y += lineHeight;

        // Message body with simple word wrap
        display.setColor(DisplayDriver::LIGHT);
        int textLen = strlen(msg.body);
        int pos = 0;
        int linesForMsg = 0;
        int maxLines = 4;
        int x = 0;
        char cs[2] = {0, 0};

        display.setCursor(0, y);
        while (pos < textLen && linesForMsg < maxLines &&
               y < display.height() - footerHeight - 2) {
          cs[0] = msg.body[pos++];
          display.print(cs);
          x++;
          if (x >= charsPerLine) {
            x = 0;
            linesForMsg++;
            y += lineHeight;
            if (linesForMsg < maxLines && y < display.height() - footerHeight - 2) {
              display.setCursor(0, y);
            }
          }
        }
        if (x > 0) y += lineHeight;
        y += 2;
      }
      display.setTextSize(1);
    }

    // Footer
    display.setTextSize(1);
    int footerY = display.height() - 12;
    display.drawRect(0, footerY - 2, display.width(), 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    display.print(MECK_TR("Q:Bk A:Add Contact", "Q:Ret A:+Contact"));
    const char* rt = MECK_TR("C:Reply", "C:R\xC3\xA9p.");
    display.setCursor(display.width() - display.getTextWidth(rt) - 2, footerY);
    display.print(rt);

    return 5000;
  }

  // ---- Compose ----
  int renderCompose(DisplayDriver& display) {
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);

    if (_enteringPhone) {
      display.print(MECK_TR("To: ", "\xC3\x80 : "));
      display.setColor(DisplayDriver::LIGHT);
      display.print(_phoneInputBuf);
      display.print("_");
    } else {
      // Show contact name if available
      char dispName[SMS_CONTACT_NAME_LEN];
      smsContacts.displayName(_composePhone, dispName, sizeof(dispName));
      char toLabel[40];
      snprintf(toLabel, sizeof(toLabel), MECK_TR("To: %s", "\xC3\x80 : %s"), dispName);
      display.print(toLabel);
    }

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, display.width(), 1);

    if (!_enteringPhone) {
      // Message body
      display.setCursor(0, 14);
      display.setColor(DisplayDriver::LIGHT);
      display.setTextSize(_prefs->smallTextSize());

      uint16_t testWidth = display.getTextWidth("MMMMMMMMMM");
      int charsPerLine = (testWidth > 0) ? (display.width() * 10) / testWidth : 20;
      if (charsPerLine < 12) charsPerLine = 12;

      int composeLH = _prefs->smallLineH() + 1;
      int y = 14;
      int x = 0;
      char cs[2] = {0, 0};
      for (int i = 0; i < _composePos; i++) {
        cs[0] = _composeBuf[i];
        display.setCursor(x * (display.width() / charsPerLine), y);
        display.print(cs);
        x++;
        if (x >= charsPerLine) {
          x = 0;
          y += composeLH;
        }
      }

      // Cursor
      display.setCursor(x * (display.width() / charsPerLine), y);
      display.print("_");
      display.setTextSize(1);
    }

    // Status bar
    display.setTextSize(1);
    int statusY = display.height() - 12;
    display.drawRect(0, statusY - 2, display.width(), 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, statusY);

    if (_enteringPhone) {
      display.print(MECK_TR("Phone#", "Num\xC3\xA9ro"));
      const char* rt = "Ent S+D:X";
      display.setCursor(display.width() - display.getTextWidth(rt) - 2, statusY);
      display.print(rt);
    } else {
      char status[16];
      snprintf(status, sizeof(status), "%d/%d", _composePos, SMS_COMPOSE_MAX);
      display.print(status);
      const char* rt = "Ent S+D:X";
      display.setCursor(display.width() - display.getTextWidth(rt) - 2, statusY);
      display.print(rt);
    }

    return 2000;
  }

  // ---- Contacts list ----
  // ---- Contact page: view / add / edit one contact ----
  void openContactPage(const char* name, const char* phone, bool isNew) {
    strncpy(_cpName, name, SMS_CONTACT_NAME_LEN - 1);
    _cpName[SMS_CONTACT_NAME_LEN - 1] = '\0';
    strncpy(_cpPhone, phone, SMS_PHONE_LEN - 1);
    _cpPhone[SMS_PHONE_LEN - 1] = '\0';
    strncpy(_cpOrigPhone, phone, SMS_PHONE_LEN - 1);
    _cpOrigPhone[SMS_PHONE_LEN - 1] = '\0';
    _cpIsNew = isNew;
    _cpCursor = 0;
    _cpEditing = false;
    _cpEditPos = 0;
    _cpEditBuf[0] = '\0';
    _cpNeedNumber = false;
    _view = CONTACT_PAGE;
  }

  int renderContactPage(DisplayDriver& display) {
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(_cpIsNew ? MECK_TR("New Contact", "Nouveau contact") : "Contact");

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, display.width(), 1);

    display.setTextSize(1);
    int lineHeight = 16;
    int y = 24;
    char rowBuf[SMS_CONTACT_NAME_LEN + 16];

    // Row 0: Name
    display.setCursor(4, y);
    display.setColor(_cpCursor == 0 ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
    display.print(_cpCursor == 0 ? "> " : "  ");
    if (_cpEditing && _cpCursor == 0) {
      snprintf(rowBuf, sizeof(rowBuf), MECK_TR("Name: %s_", "Nom : %s_"), _cpEditBuf);
    } else {
      snprintf(rowBuf, sizeof(rowBuf), MECK_TR("Name: %s", "Nom : %s"), _cpName);
    }
    display.print(rowBuf);
    y += lineHeight;

    // Row 1: Number
    display.setCursor(4, y);
    display.setColor(_cpCursor == 1 ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
    display.print(_cpCursor == 1 ? "> " : "  ");
    if (_cpEditing && _cpCursor == 1) {
      snprintf(rowBuf, sizeof(rowBuf), MECK_TR("Number: %s_", "Num\xC3\xA9ro : %s_"), _cpEditBuf);
    } else {
      snprintf(rowBuf, sizeof(rowBuf), MECK_TR("Number: %s", "Num\xC3\xA9ro : %s"), _cpPhone);
    }
    display.print(rowBuf);
    y += lineHeight;

    // Row 2: Save
    display.setCursor(4, y);
    display.setColor(_cpCursor == 2 ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
    display.print(_cpCursor == 2 ? "> " : "  ");
    display.print(MECK_TR("Save", "Enregistrer"));
    y += lineHeight;

    if (_cpNeedNumber) {
      display.setTextSize(_prefs->smallTextSize());
      display.setColor(DisplayDriver::YELLOW);
      display.setCursor(4, y + 4);
      display.print(MECK_TR("A number is required", "Un num\xC3\xA9ro est requis"));
      display.setTextSize(1);
    }

    // Footer
    display.setTextSize(1);
    int footerY = display.height() - 12;
    display.drawRect(0, footerY - 2, display.width(), 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    if (_cpEditing) {
      display.print(MECK_TR("Sh+Del:Cancel", "Sh+Del:Annuler"));
      const char* rt = MECK_TR("Ent:Done", "Ent:OK");
      display.setCursor(display.width() - display.getTextWidth(rt) - 6, footerY);
      display.print(rt);
    } else {
      display.print(MECK_TR("Q:Back", "Q:Ret"));
      if (!_cpIsNew) {
        const char* mid = MECK_TR("F:Dial D:Del", "F:Appel D:Sup");
        display.setCursor((display.width() - display.getTextWidth(mid)) / 2, footerY);
        display.print(mid);
      }
      const char* rt = MECK_TR("Ent:Sel", "Ent:S\xC3\xA9l");
      display.setCursor(display.width() - display.getTextWidth(rt) - 6, footerY);
      display.print(rt);
    }

    return 5000;
  }

  bool handleContactPageInput(char c) {
    // --- Field editing ---
    if (_cpEditing) {
      if (c == '\r') {
        _cpEditBuf[_cpEditPos] = '\0';
        if (_cpCursor == 0) {
          strncpy(_cpName, _cpEditBuf, SMS_CONTACT_NAME_LEN - 1);
          _cpName[SMS_CONTACT_NAME_LEN - 1] = '\0';
        } else {
          strncpy(_cpPhone, _cpEditBuf, SMS_PHONE_LEN - 1);
          _cpPhone[SMS_PHONE_LEN - 1] = '\0';
        }
        _cpEditing = false;
        return true;
      }
      if (c == 0x18) {  // Shift+Backspace -- abandon this field edit
        _cpEditing = false;
        return true;
      }
      if (c == '\b') {
        if (_cpEditPos > 0) {
          _cpEditPos--;
          _cpEditBuf[_cpEditPos] = '\0';
        }
        return true;
      }
      int limit = (_cpCursor == 0) ? SMS_CONTACT_NAME_LEN - 1 : SMS_PHONE_LEN - 1;
      if (c >= 32 && c < 127 && _cpEditPos < limit) {
        _cpEditBuf[_cpEditPos++] = c;
        _cpEditBuf[_cpEditPos] = '\0';
      }
      return true;  // consume all keys while editing
    }

    // --- Navigation ---
    switch (c) {
      case 'w': case 'W':
        if (_cpCursor > 0) _cpCursor--;
        _cpNeedNumber = false;
        return true;

      case 's': case 'S':
        if (_cpCursor < 2) _cpCursor++;
        _cpNeedNumber = false;
        return true;

      case '\r':
        if (_cpCursor == 2) {
          saveContactPage();
        } else {
          const char* src = (_cpCursor == 0) ? _cpName : _cpPhone;
          strncpy(_cpEditBuf, src, sizeof(_cpEditBuf) - 1);
          _cpEditBuf[sizeof(_cpEditBuf) - 1] = '\0';
          _cpEditPos = strlen(_cpEditBuf);
          _cpEditing = true;
          _cpNeedNumber = false;
        }
        return true;

      case 'f': case 'F':  // Dial this contact
        if (!_cpIsNew && _cpPhone[0]) startCall(_cpPhone);
        return true;

      case 'd': case 'D':  // Delete this contact
        if (!_cpIsNew && _cpOrigPhone[0]) {
          smsContacts.remove(_cpOrigPhone);
          Serial.printf("[SMSContacts] Deleted: %s\n", _cpOrigPhone);
          returnToContacts();
        }
        return true;

      case 'q':
      case KEY_CANCEL:  // Back without saving
        returnToContacts();
        return true;

      default:
        return false;
    }
  }

  void saveContactPage() {
    if (_cpPhone[0] == '\0') {
      _cpNeedNumber = true;   // number is the storage key, so it cannot be blank
      return;
    }
    // Renaming the number is a remove-then-add, since contacts are keyed on it
    if (!_cpIsNew && _cpOrigPhone[0] && strcmp(_cpOrigPhone, _cpPhone) != 0) {
      smsContacts.remove(_cpOrigPhone);
    }
    smsContacts.set(_cpPhone, _cpName);
    Serial.printf("[SMSContacts] Saved: %s = %s\n", _cpPhone, _cpName);
    returnToContacts();
  }

  void returnToContacts() {
    int cnt = smsContacts.count();
    if (_contactsCursor >= cnt) _contactsCursor = (cnt > 0) ? cnt - 1 : 0;
    _view = CONTACTS;
  }

  int renderContacts(DisplayDriver& display) {
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(MECK_TR("SMS Contacts", "Contacts SMS"));

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, display.width(), 1);

    int cnt = smsContacts.count();

    if (cnt == 0) {
      display.setTextSize(_prefs->smallTextSize());
      display.setColor(DisplayDriver::LIGHT);
      display.setCursor(0, 25);
      display.print(MECK_TR("No contacts saved", "Aucun contact enregistr\xC3\xA9"));
      display.setCursor(0, 37);
      display.print(MECK_TR("Press A to add one", "A pour en ajouter un"));
      display.setTextSize(1);
    } else {
      display.setTextSize(_prefs->smallTextSize());
      int lineHeight = _prefs->smallLineH() + 1;
      int y = 14;

      int visibleCount = (display.height() - 14 - 14) / (lineHeight * 2 + 2);
      if (visibleCount < 1) visibleCount = 1;

      // Adjust scroll
      if (_contactsCursor >= cnt) _contactsCursor = cnt - 1;
      if (_contactsCursor < 0) _contactsCursor = 0;
      if (_contactsCursor < _contactsScrollTop) _contactsScrollTop = _contactsCursor;
      if (_contactsCursor >= _contactsScrollTop + visibleCount) {
        _contactsScrollTop = _contactsCursor - visibleCount + 1;
      }

      for (int vi = 0; vi < visibleCount && (_contactsScrollTop + vi) < cnt; vi++) {
        int idx = _contactsScrollTop + vi;
        const SMSContact& ct = smsContacts.get(idx);
        if (!ct.valid) continue;

        bool selected = (idx == _contactsCursor);

        // Name
        display.setCursor(0, y);
        display.setColor(selected ? DisplayDriver::GREEN : DisplayDriver::LIGHT);
        if (selected) display.print("> ");
        display.print(ct.name);
        y += lineHeight;

        // Phone (dimmer)
        display.setColor(DisplayDriver::LIGHT);
        display.setCursor(12, y);
        display.print(ct.phone);
        y += lineHeight + 2;
      }
      display.setTextSize(1);
    }

    // Footer
    display.setTextSize(1);
    int footerY = display.height() - 12;
    display.drawRect(0, footerY - 2, display.width(), 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    display.print(MECK_TR("Q:Back", "Q:Ret"));
    const char* mid = MECK_TR("A:Add", "A:Ajouter");
    display.setCursor((display.width() - display.getTextWidth(mid)) / 2, footerY);
    display.print(mid);
    const char* rt = MECK_TR("Ent:Open", "Ent:Ouvrir");
    display.setCursor(display.width() - display.getTextWidth(rt) - 6, footerY);
    display.print(rt);

    return 5000;
  }

  // ---- Edit contact ----
  int renderEditContact(DisplayDriver& display) {
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(_editIsNew ? MECK_TR("Add Contact", "Ajouter un contact") : MECK_TR("Edit Contact", "Modifier le contact"));

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, display.width(), 1);

    // Phone number (read-only)
    display.setTextSize(_prefs->smallTextSize());
    display.setColor(DisplayDriver::LIGHT);
    display.setCursor(0, 16);
    display.print(MECK_TR("Phone: ", "Num\xC3\xA9ro : "));
    display.print(_editPhone);

    // Name input
    display.setCursor(0, 30);
    display.setColor(DisplayDriver::YELLOW);
    display.print(MECK_TR("Name: ", "Nom : "));
    display.setColor(DisplayDriver::LIGHT);
    display.print(_editNameBuf);
    display.print("_");

    display.setTextSize(1);

    // Footer
    display.setTextSize(1);
    int footerY = display.height() - 12;
    display.drawRect(0, footerY - 2, display.width(), 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    display.print("S+D:X");
    const char* rt = MECK_TR("Ent:Save", "Ent:Enreg.");
    display.setCursor(display.width() - display.getTextWidth(rt) - 2, footerY);
    display.print(rt);

    return 2000;
  }

  // ---- Dialing out (waiting for remote answer) ----
  int renderDialingOut(DisplayDriver& display) {
    int W = display.width();
    int H = display.height();

    // Header
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(MECK_TR("Calling", "Appel"));

    renderSignalIndicator(display, W - 2, 0);

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, W, 1);

    // Contact name (left-aligned)
    char dispName[SMS_CONTACT_NAME_LEN];
    smsContacts.displayName(_callPhone, dispName, sizeof(dispName));

    display.setTextSize(1);
    display.setColor(DisplayDriver::LIGHT);
    display.setCursor(4, 20);
    display.print(dispName);

    // Phone number below name (smaller, dimmer)
    display.setTextSize(_prefs->smallTextSize());
    display.setColor(DisplayDriver::LIGHT);
    display.setCursor(4, 36);
    display.print(_callPhone);

    // Animated dots (centered)
    _callDotAnim = (_callDotAnim + 1) % 4;
    char dots[4] = {0};
    for (int i = 0; i < (int)_callDotAnim; i++) dots[i] = '.';

    display.setTextSize(1);
    display.setColor(DisplayDriver::YELLOW);
    const char* dialLabel = MECK_TR("Dialing", "Num\xC3\xA9rotation");
    uint16_t dialW = display.getTextWidth(dialLabel);
    display.setCursor((W - dialW) / 2 - 6, H / 2 + 4);
    display.print(dialLabel);
    display.print(dots);

    // Footer
    display.setTextSize(1);
    int footerY = H - 12;
    display.drawRect(0, footerY - 2, W, 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    display.print(MECK_TR("Ent/Sh+Del:Hang up", "Ent/Sh+Del:Raccrocher"));

    return 800;  // Fast refresh for dot animation
  }

  // ---- Incoming call (ringing) ----
  // Answer / Reject touch buttons (virtual 128x128 coordinates), shared with
  // handleTouch()
  static const int CALL_BTN_Y = 84;
  static const int CALL_BTN_W = 60;
  static const int CALL_BTN_H = 26;
  static const int CALL_BTN_ANSWER_X = 2;
  static const int CALL_BTN_REJECT_X = 66;

  void drawCallButton(DisplayDriver& display, int x, const char* label, DisplayDriver::Color color) {
    display.setColor(color);
    display.drawRect(x, CALL_BTN_Y, CALL_BTN_W, CALL_BTN_H);
    display.setTextSize(1);
    if (display.getTextWidth(label) > CALL_BTN_W - 4) display.setTextSize(_prefs->smallTextSize());
    display.setCursor(x + (CALL_BTN_W - (int)display.getTextWidth(label)) / 2, CALL_BTN_Y + (CALL_BTN_H - 8) / 2);
    display.print(label);
  }

  int renderIncomingCall(DisplayDriver& display) {
    int W = display.width();
    int H = display.height();

    // Header
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(MECK_TR("Incoming Call", "Appel entrant"));

    renderSignalIndicator(display, W - 2, 0);

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, W, 1);

    // Caller name (left-aligned)
    char dispName[SMS_CONTACT_NAME_LEN];
    smsContacts.displayName(_callPhone, dispName, sizeof(dispName));

    display.setTextSize(1);
    display.setColor(DisplayDriver::LIGHT);
    display.setCursor(4, 20);
    display.print(dispName);

    // Phone number below name (smaller, dimmer)
    display.setTextSize(_prefs->smallTextSize());
    display.setColor(DisplayDriver::LIGHT);
    display.setCursor(4, 36);
    display.print(_callPhone);

    // Ringing indicator (centered)
    _callDotAnim = (_callDotAnim + 1) % 4;
    char dots[4] = {0};
    for (int i = 0; i < (int)_callDotAnim; i++) dots[i] = '.';

    display.setTextSize(1);
    display.setColor(DisplayDriver::YELLOW);
    const char* ringLabel = MECK_TR("Ringing", "Sonnerie");
    uint16_t ringW = display.getTextWidth(ringLabel);
    display.setCursor((W - ringW) / 2 - 6, H / 2 + 4);
    display.print(ringLabel);
    display.print(dots);

    drawCallButton(display, CALL_BTN_ANSWER_X, MECK_TR("Answer", "R\xC3\xA9pondre"), DisplayDriver::GREEN);
    drawCallButton(display, CALL_BTN_REJECT_X, MECK_TR("Reject", "Rejeter"), DisplayDriver::YELLOW);

    // Footer
    display.setTextSize(1);
    int footerY = H - 12;
    display.drawRect(0, footerY - 2, W, 1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, footerY);
    display.print(MECK_TR("Ent:Answer", "Ent:R\xC3\xA9pondre"));
    const char* rt = MECK_TR("Sh+Del:Reject", "Sh+Del:Rejet");
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(W - display.getTextWidth(rt) - 2, footerY);
    display.print(rt);

    // Each e-ink refresh blocks for ~650 ms, and a quick button press or tap
    // during it goes unseen, so keep the ring animation slow
#ifdef MECK_CALL_RINGTONE
    // An MP3 ringtone skips during a refresh, so stop the animation for it
    if (_prefs->ringtone[0] != '\0' && _prefs->ringtone[0] != RINGTONE_VIBRATE_MARKER[0]) return 60000;
#endif
    return 4000;
  }

  // ---- In call (active voice call) ----
  int renderInCall(DisplayDriver& display) {
    int W = display.width();
    int H = display.height();

    // Header
    display.setTextSize(1);
    display.setColor(DisplayDriver::GREEN);
    display.setCursor(0, 0);
    display.print(MECK_TR("In Call", "En appel"));

    renderSignalIndicator(display, W - 2, 0);

    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, W, 1);

    // Contact name (left-aligned)
    char dispName[SMS_CONTACT_NAME_LEN];
    smsContacts.displayName(_callPhone, dispName, sizeof(dispName));

    display.setTextSize(1);
    display.setColor(DisplayDriver::LIGHT);
    display.setCursor(4, 20);
    display.print(dispName);

    // Phone number below name (smaller, dimmer)
    display.setTextSize(_prefs->smallTextSize());
    display.setColor(DisplayDriver::LIGHT);
    display.setCursor(4, 36);
    display.print(_callPhone);

    // Call timer (centered)
    unsigned long elapsed = 0;
    if (_callConnectTime > 0) {
      elapsed = (millis() - _callConnectTime) / 1000;
    }
    char timeBuf[12];
    snprintf(timeBuf, sizeof(timeBuf), "%02lu:%02lu", elapsed / 60, elapsed % 60);

    display.setTextSize(1);
    display.setColor(DisplayDriver::LIGHT);
    uint16_t timerW = display.getTextWidth(timeBuf);
    display.setCursor((W - timerW) / 2, H / 2 + 4);
    display.print(timeBuf);

    // Volume (left-aligned)
    display.setTextSize(_prefs->smallTextSize());
    display.setColor(DisplayDriver::LIGHT);
    char volLabel[12];
    snprintf(volLabel, sizeof(volLabel), "Vol: %d/5", _callVolume);
    display.setCursor(4, H / 2 + 28);
    display.print(volLabel);
    display.setTextSize(1);

    // Footer
    display.setTextSize(1);
    int footerY = H - 12;
    display.drawRect(0, footerY - 2, W, 1);
    display.setColor(DisplayDriver::YELLOW);
    display.setCursor(0, footerY);
    display.print(MECK_TR("Ent:Hang  W/S:Vol 0-9:DTMF", "Ent:Racc.  W/S:Vol 0-9:DTMF"));

    return 1000;  // 1s refresh for timer
  }

  // =========================================================================
  // INPUT HANDLING
  // =========================================================================

  bool handleInput(char c) override {
    switch (_view) {
      case APP_MENU:      return handleAppMenuInput(c);
      case CALL_LOG:      return handleCallLogInput(c);
      case CONTACT_PAGE:  return handleContactPageInput(c);
      case INBOX:         return handleInboxInput(c);
      case CONVERSATION:  return handleConversationInput(c);
      case COMPOSE:       return handleComposeInput(c);
      case CONTACTS:      return handleContactsInput(c);
      case EDIT_CONTACT:  return handleEditContactInput(c);
      case PHONE_DIALER:  return handlePhoneDialerInput(c);
      case DIALING_OUT:   return handleDialingOutInput(c);
      case INCOMING_CALL: return handleIncomingCallInput(c);
      case IN_CALL:       return handleInCallInput(c);
    }
    return false;
  }

  // ---- App menu input ----
  bool handleAppMenuInput(char c) {
    switch (c) {
      case 'w': case 'W':
        if (_menuCursor > 0) _menuCursor--;
        return true;

      case 's': case 'S':
        if (_menuCursor < 3) _menuCursor++;
        return true;

      case '\r':  // Enter - select menu item
        if (_menuCursor == 0) {
          // Phone dialer
          _phoneInputBuf[0] = '\0';
          _phoneInputPos = 0;
          _view = PHONE_DIALER;
        } else if (_menuCursor == 1) {
          // Call Log
          if (_sdReady) {
            smsStore.markMissedSeen();
            refreshCallLog();
          }
          _callLogCursor = 0;
          _callLogScrollTop = 0;
          _view = CALL_LOG;
        } else if (_menuCursor == 2) {
          // Contacts
          _contactsCursor = 0;
          _contactsScrollTop = 0;
          _contactsReturnView = APP_MENU;
          _view = CONTACTS;
        } else {
          // SMS Inbox
          if (_sdReady) refreshInbox();
          _inboxCursor = 0;
          _inboxScrollTop = 0;
          _view = INBOX;
        }
        return true;

      case KEY_CANCEL:  // Back to home (handled by main.cpp)
        return false;

      default:
        return false;
    }
  }

  // ---- Phone dialer input (keyboard) ----
  //
  // Three ways to enter digits:
  //   1. Touch the on-screen numpad
  //   2. Sym+key (normal keyboard number entry)
  //   3. Just press the letter key — the dialer maps it automatically
  //      using the silk-screened number labels on the keyboard:
  //        w=1 e=2 r=3 | s=4 d=5 f=6 | z=7 x=8 c=9
  //        q=# a=* o=+ | 0=mic key (arrives as sym+'0')

  // Map a letter key to its dialer equivalent (0 = no mapping)
  // Note: 'q' is reserved for back navigation, use sym+q or touch for '#'
  char dialerKeyMap(char c) {
    switch (c) {
      case 'w': return '1';  case 'e': return '2';  case 'r': return '3';
      case 's': return '4';  case 'd': return '5';  case 'f': return '6';
      case 'z': return '7';  case 'x': return '8';  case 'c': return '9';
      case 'a': return '*';  case 'o': return '+';
      default:  return 0;
    }
  }

  bool handlePhoneDialerInput(char c) {
    switch (c) {
      case '\r':  // Enter - place call
        if (_phoneInputPos > 0) {
          _phoneInputBuf[_phoneInputPos] = '\0';
          startCall(_phoneInputBuf);
        }
        return true;

      case '\b':  // Backspace
        if (_phoneInputPos > 0) {
          _phoneInputPos--;
          _phoneInputBuf[_phoneInputPos] = '\0';
        }
        return true;

      case KEY_CANCEL:  // Back to app menu
        _phoneInputBuf[0] = '\0';
        _phoneInputPos = 0;
        _view = APP_MENU;
        return true;

      default:
        // Accept phone number characters directly (from sym+key)
        if ((c >= '0' && c <= '9') || c == '+' || c == '*' || c == '#') {
          if (_phoneInputPos < SMS_PHONE_LEN - 1) {
            _phoneInputBuf[_phoneInputPos++] = c;
            _phoneInputBuf[_phoneInputPos] = '\0';
          }
          return true;
        }
        // Map plain letter keys to their silk-screened number equivalents
        char mapped = dialerKeyMap(c);
        if (mapped) {
          if (_phoneInputPos < SMS_PHONE_LEN - 1) {
            _phoneInputBuf[_phoneInputPos++] = mapped;
            _phoneInputBuf[_phoneInputPos] = '\0';
          }
          return true;
        }
        return true;
    }
  }

  // ---- Touch numpad input (called from main loop when touch detected) ----

  // Process a touch event at PHYSICAL display coordinates (px, py).
  // The touch controller reports 240x320; display draws in virtual coords.
  // Returns true if the touch was consumed (a button was pressed).
  // Caller should call forceRefresh() after this returns true.
  //
  // dispW/dispH: virtual display dimensions (display.width()/height())
  // physW/physH: physical touch panel dimensions (240/320)
  bool handleTouch(int16_t px, int16_t py, int dispW = 128, int dispH = 128,
                   int physW = 240, int physH = 320) {
    // App menu: first tap highlights a row, tapping the same row again opens it
    if (_view == APP_MENU) {
      int my = (int)py * dispH / physH;
      const int menuTop   = 24;   // must match renderAppMenu
      const int menuLineH = 16;
      for (int i = 0; i < 4; i++) {
        if (my >= menuTop + i * menuLineH && my < menuTop + (i + 1) * menuLineH) {
          if (_menuCursor == i) {
            handleAppMenuInput(0x0D);   // second tap == Enter
          } else {
            _menuCursor = i;
          }
          _needsRefresh = true;
          return true;
        }
      }
      return false;
    }

    // Incoming call: the Answer and Reject buttons, same as Enter and Shift+Del
    if (_view == INCOMING_CALL) {
      int cx = (int)px * dispW / physW;
      int cy = (int)py * dispH / physH - EINK_Y_OFFSET;   // the display driver draws this much lower
      if (cy < CALL_BTN_Y || cy >= CALL_BTN_Y + CALL_BTN_H) return false;
      if (cx >= CALL_BTN_ANSWER_X && cx < CALL_BTN_ANSWER_X + CALL_BTN_W) return handleIncomingCallInput('\r');
      if (cx >= CALL_BTN_REJECT_X && cx < CALL_BTN_REJECT_X + CALL_BTN_W) return handleIncomingCallInput(KEY_CANCEL);
      return false;
    }

    if (_view != PHONE_DIALER) return false;

    // Map physical touch coordinates to virtual display coordinates
    int x = (int)px * dispW / physW;
    int y = (int)py * dispH / physH;

    // Compute layout (must match renderPhoneDialer)
    int headerH    = 12;
    int phoneFieldH = 14;
    int footerH    = 12;
    int numpadTop  = headerH + phoneFieldH;
    int numpadH    = dispH - numpadTop - footerH;
    int rowH       = numpadH / NUMPAD_ROWS;
    int colW       = dispW / NUMPAD_COLS;

    // Check bounds: must be within numpad grid
    if (y < numpadTop || y >= numpadTop + NUMPAD_ROWS * rowH) return false;
    if (x < 0 || x >= NUMPAD_COLS * colW) return false;

    // Map coordinates to grid cell
    int col = x / colW;
    int row = (y - numpadTop) / rowH;

    if (col < 0 || col >= NUMPAD_COLS || row < 0 || row >= NUMPAD_ROWS) return false;

    char c = numpadChar(row, col);
    bool changed = false;

    if (c == '\r') {
      // CALL button
      if (_phoneInputPos > 0) {
        _phoneInputBuf[_phoneInputPos] = '\0';
        startCall(_phoneInputBuf);
        changed = true;
      }
    } else if (c == '\b') {
      // DEL button
      if (_phoneInputPos > 0) {
        _phoneInputPos--;
        _phoneInputBuf[_phoneInputPos] = '\0';
        changed = true;
      }
    } else {
      // Digit/symbol button
      if (_phoneInputPos < SMS_PHONE_LEN - 1) {
        _phoneInputBuf[_phoneInputPos++] = c;
        _phoneInputBuf[_phoneInputPos] = '\0';
        changed = true;
      }
    }

    Serial.printf("[Touch] Numpad: phys=(%d,%d) virt=(%d,%d) row=%d col=%d btn=%s %s\n",
                  px, py, x, y, row, col, numpadLabel(row, col),
                  changed ? "OK" : "NOOP");
    return changed;
  }

  // clearTouch() is a no-op with time-based debounce, kept for API compat
  void clearTouch() { }

  // ---- Inbox input ----
  bool handleInboxInput(char c) {
    switch (c) {
      case 'w': case 'W':
        if (_inboxCursor > 0) _inboxCursor--;
        return true;

      case 's': case 'S':
        if (_inboxCursor < _convCount - 1) _inboxCursor++;
        return true;

      case '\r':  // Enter - open conversation
        if (_convCount > 0 && _inboxCursor < _convCount) {
          strncpy(_activePhone, _conversations[_inboxCursor].phone, SMS_PHONE_LEN - 1);
          smsStore.markConversationRead(_activePhone);
          _conversations[_inboxCursor].unreadCount = 0;
          refreshConversation();
          _view = CONVERSATION;
        }
        return true;

      case 'c': case 'C':  // New conversation
        _composeNewConversation = true;
        _enteringPhone = true;
        _phoneInputBuf[0] = '\0';
        _phoneInputPos = 0;
        _composeBuf[0] = '\0';
        _composePos = 0;
        _view = COMPOSE;
        return true;

      case 'd': case 'D':  // Open contacts list
        _contactsCursor = 0;
        _contactsScrollTop = 0;
        _contactsReturnView = INBOX;
        _view = CONTACTS;
        return true;

      case 'q':
      case KEY_CANCEL:  // Back to app menu
        _view = APP_MENU;
        _menuCursor = 0;
        return true;

      default:
        return false;
    }
  }

  // ---- Conversation input ----
  bool handleConversationInput(char c) {
    switch (c) {
      case 'w': case 'W':
        if (_msgScrollPos > 0) _msgScrollPos--;
        return true;

      case 's': case 'S':
        if (_msgScrollPos < _msgCount - 1) _msgScrollPos++;
        return true;

      case 'c': case 'C':  // Reply to this conversation
        _composeNewConversation = false;
        _enteringPhone = false;
        strncpy(_composePhone, _activePhone, SMS_PHONE_LEN - 1);
        _composeBuf[0] = '\0';
        _composePos = 0;
        _view = COMPOSE;
        return true;

      case 'f': case 'F':  // Call this number
        if (_activePhone[0] != '\0') {
          startCall(_activePhone);
        }
        return true;

      case 'a': case 'A': {  // Add/edit contact for this number
        strncpy(_editPhone, _activePhone, SMS_PHONE_LEN - 1);
        _editPhone[SMS_PHONE_LEN - 1] = '\0';
        _editReturnView = CONVERSATION;

        const char* existing = smsContacts.lookup(_activePhone);
        if (existing) {
          _editIsNew = false;
          strncpy(_editNameBuf, existing, SMS_CONTACT_NAME_LEN - 1);
          _editNameBuf[SMS_CONTACT_NAME_LEN - 1] = '\0';
          _editNamePos = strlen(_editNameBuf);
        } else {
          _editIsNew = true;
          _editNameBuf[0] = '\0';
          _editNamePos = 0;
        }
        _view = EDIT_CONTACT;
        return true;
      }

      case 'q':
      case KEY_CANCEL:  // Back to inbox
        refreshInbox();
        _view = INBOX;
        return true;

      default:
        return false;
    }
  }

  // ---- Compose input ----
  bool handleComposeInput(char c) {
    if (_enteringPhone) {
      return handlePhoneInput(c);
    }

    switch (c) {
      case '\r': {  // Enter - send SMS
        if (_composePos > 0) {
          _composeBuf[_composePos] = '\0';
          bool queued = modemManager.sendSMS(_composePhone, _composeBuf);
          if (_sdReady) {
            uint32_t ts = (uint32_t)time(nullptr);
            smsStore.saveMessage(_composePhone, _composeBuf, true, ts);
          }
          Serial.printf("[SMS] %s to %s: %s\n",
                        queued ? "Queued" : "Queue full", _composePhone, _composeBuf);
        }
        _composeBuf[0] = '\0';
        _composePos = 0;
        refreshInbox();
        _view = INBOX;
        return true;
      }

      case '\b':  // Backspace
        if (_composePos > 0) {
          _composePos--;
          _composeBuf[_composePos] = '\0';
        }
        return true;

      case 0x18:  // Shift+Backspace (cancel)
        _composeBuf[0] = '\0';
        _composePos = 0;
        refreshInbox();
        _view = INBOX;
        return true;

      default:
        if (c >= 32 && c < 127 && _composePos < SMS_COMPOSE_MAX) {
          _composeBuf[_composePos++] = c;
          _composeBuf[_composePos] = '\0';
        }
        return true;
    }
  }

  // ---- Phone number input (for compose) ----
  bool handlePhoneInput(char c) {
    switch (c) {
      case '\r':  // Done entering phone, move to body
        if (_phoneInputPos > 0) {
          _phoneInputBuf[_phoneInputPos] = '\0';
          strncpy(_composePhone, _phoneInputBuf, SMS_PHONE_LEN - 1);
          _enteringPhone = false;
          _composeBuf[0] = '\0';
          _composePos = 0;
        }
        return true;

      case '\b':
        if (_phoneInputPos > 0) {
          _phoneInputPos--;
          _phoneInputBuf[_phoneInputPos] = '\0';
        }
        return true;

      case 0x18:  // Shift+Backspace (cancel)
        _phoneInputBuf[0] = '\0';
        _phoneInputPos = 0;
        refreshInbox();
        _view = INBOX;
        _enteringPhone = false;
        return true;

      default:
        if (_phoneInputPos < SMS_PHONE_LEN - 1 &&
            ((c >= '0' && c <= '9') || c == '+' || c == '*' || c == '#')) {
          _phoneInputBuf[_phoneInputPos++] = c;
          _phoneInputBuf[_phoneInputPos] = '\0';
        }
        return true;
    }
  }

  // ---- Contacts list input ----
  bool handleContactsInput(char c) {
    int cnt = smsContacts.count();

    switch (c) {
      case 'w': case 'W':
        if (_contactsCursor > 0) _contactsCursor--;
        return true;

      case 's': case 'S':
        if (_contactsCursor < cnt - 1) _contactsCursor++;
        return true;

      case '\r':  // Enter - open the contact page
        if (cnt > 0 && _contactsCursor < cnt) {
          const SMSContact& ct = smsContacts.get(_contactsCursor);
          openContactPage(ct.name, ct.phone, false);
        }
        return true;

      case 'a': case 'A':  // Add a new contact
        openContactPage("", "", true);
        return true;

      case 'm': case 'M':  // Compose an SMS to the selected contact
        if (cnt > 0 && _contactsCursor < cnt) {
          const SMSContact& ct = smsContacts.get(_contactsCursor);
          _composeNewConversation = true;
          _enteringPhone = false;
          strncpy(_composePhone, ct.phone, SMS_PHONE_LEN - 1);
          _composeBuf[0] = '\0';
          _composePos = 0;
          _view = COMPOSE;
        }
        return true;

      case 'f': case 'F':  // Call selected contact
        if (cnt > 0 && _contactsCursor < cnt) {
          const SMSContact& ct = smsContacts.get(_contactsCursor);
          startCall(ct.phone);
        }
        return true;

      case 'q':
      case KEY_CANCEL:  // Back to wherever the list was opened from
        if (_contactsReturnView == INBOX) {
          refreshInbox();
          _view = INBOX;
        } else {
          _view = APP_MENU;
          _menuCursor = 2;
        }
        return true;

      default:
        return false;
    }
  }

  // ---- Edit contact input ----
  bool handleEditContactInput(char c) {
    switch (c) {
      case '\r':  // Enter - save contact
        if (_editNamePos > 0) {
          _editNameBuf[_editNamePos] = '\0';
          smsContacts.set(_editPhone, _editNameBuf);
          Serial.printf("[SMSContacts] Saved: %s = %s\n", _editPhone, _editNameBuf);
        }
        if (_editReturnView == CONVERSATION) {
          refreshConversation();
        } else {
          refreshInbox();
        }
        _view = _editReturnView;
        return true;

      case '\b':  // Backspace
        if (_editNamePos > 0) {
          _editNamePos--;
          _editNameBuf[_editNamePos] = '\0';
        }
        return true;

      case 0x18:  // Shift+Backspace (cancel without saving)
        if (_editReturnView == CONVERSATION) {
          refreshConversation();
        } else {
          refreshInbox();
        }
        _view = _editReturnView;
        return true;

      default:
        if (c >= 32 && c < 127 && _editNamePos < SMS_CONTACT_NAME_LEN - 1) {
          _editNameBuf[_editNamePos++] = c;
          _editNameBuf[_editNamePos] = '\0';
        }
        return true;
    }
  }

  // ---- Dialing out input (Enter or Shift+Del to cancel/hang up) ----
  bool handleDialingOutInput(char c) {
    switch (c) {
      case '\r':  // Enter - hang up
      case KEY_CANCEL:
        modemManager.hangupCall();
        _view = _callReturnView;
        _callPhone[0] = '\0';
        return true;

      default:
        return true;  // Absorb all other keys
    }
  }

  // ---- Incoming call input (Enter to answer, Shift+Del to reject) ----
  bool handleIncomingCallInput(char c) {
    switch (c) {
      case '\r':  // Enter - answer call
        modemManager.answerCall();
        return true;

      case KEY_CANCEL:  // Reject call
        modemManager.hangupCall();
        _view = _callReturnView;
        _callPhone[0] = '\0';
        return true;

      default:
        return true;  // Absorb all other keys
    }
  }

  // ---- In call input (hangup, volume, DTMF) ----
  bool handleInCallInput(char c) {
    switch (c) {
      case '\r':  // Enter - hang up
      case KEY_CANCEL:
        modemManager.hangupCall();
        _view = _callReturnView;
        _callPhone[0] = '\0';
        _callConnectTime = 0;
        return true;

      case 'w': case 'W':  // Volume up
        if (_callVolume < 5) {
          _callVolume++;
          modemManager.setCallVolume(_callVolume);
        }
        return true;

      case 's': case 'S':  // Volume down
        if (_callVolume > 0) {
          _callVolume--;
          modemManager.setCallVolume(_callVolume);
        }
        return true;

      default:
        // DTMF tones: 0-9, *, #
        if ((c >= '0' && c <= '9') || c == '*' || c == '#') {
          modemManager.sendDTMF(c);
        }
        return true;  // Absorb all keys during call
    }
  }
};

#endif // SMS_SCREEN_H
#endif // HAS_4G_MODEM