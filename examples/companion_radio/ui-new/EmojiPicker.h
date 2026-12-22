#pragma once

// Emoji Picker with scrolling grid and scroll bar
// 5 columns, 4 visible rows, scrollable through all EMOJI_TOTAL emoji
// WASD navigation, Enter to select, $/Shift+Del to cancel

#include <helpers/ui/DisplayDriver.h>
#include "EmojiSprites.h"

#define EMOJI_PICKER_COLS 5
#define EMOJI_PICKER_VISIBLE_ROWS 4
#define EMOJI_PICKER_TOTAL_ROWS ((EMOJI_TOTAL + EMOJI_PICKER_COLS - 1) / EMOJI_PICKER_COLS)

static const char* const EMOJI_LABELS[EMOJI_TOTAL] = {
  // Faces/emotion
  "Lol",    // 0  joy
  "Sad",    // 1  frown
  "Cry",    // 2  loudly_crying
  "Grim",   // 3  grimace
  "Zany",   // 4  zany_face
  "100",    // 5  hundred_points
  "Grin",   // 6  grinning
  "Cowb",   // 7  cowboy
  // Thumbsup + heart
  "Like",   // 8  thumbsup
  "Love",   // 9  heart
  // Everything else
  "WiFi",   // 10 wireless
  "Inf",    // 11 infinity
  "Rex",    // 12 trex
  "Skul",   // 13 skull
  "Cros",   // 14 cross
  "Bolt",   // 15 lightning
  "Hat",    // 16 tophat
  "Moto",   // 17 motorcycle
  "Leaf",   // 18 seedling
  "AU",     // 19 flag_au
  "Umbr",   // 20 umbrella
  "Eye",    // 21 nazar
  "Glob",   // 22 globe
  "Rad",    // 23 radioactive
  "Cow",    // 24 cow
  "ET",     // 25 alien
  "Inv",    // 26 invader
  "Dagr",   // 27 dagger
  "Mtn",    // 28 mountain
  "End",    // 29 end_arrow
  "Ring",   // 30 hollow_circle
  "Drag",   // 31 dragon
  "Web",    // 32 globe_meridians
  "Eggp",   // 33 eggplant
  "Shld",   // 34 shield
  "Gogl",   // 35 goggles
  "Lzrd",   // 36 lizard
  "Roo",    // 37 kangaroo
  "Fthr",   // 38 feather
  "Sun",    // 39 bright
  "Wave",   // 40 part_alt
  "Boat",   // 41 motorboat
  "Domi",   // 42 domino
  "Dish",   // 43 satellite
  "Pass",   // 44 customs
  "Whl",    // 45 wheel
  "Koal",   // 46 koala
  "Knob",   // 47 control_knobs
  "Pch",    // 48 peach
  "Race",   // 49 racing_car
  "Mous",   // 50 mouse
  "Shrm",   // 51 mushroom
  "Bio",    // 52 biohazard
  "Pnda",   // 53 panda
  "Bang",   // 54 anger
  "DrgF",   // 55 dragon_face
  "Pagr",   // 56 pager
  "Bee",    // 57 bee
  "Bulb",   // 58 bulb
  "Cat",    // 59 cat
  "Flur",   // 60 fleur
  "Moon",   // 61 moon
  "Cafe",   // 62 coffee
  "Toth",   // 63 tooth
  "Prtz",   // 64 pretzel
  "Abac",   // 65 abacus
  "Moai",   // 66 moai
  "Hiii",   // 67 tipping
  "Hedg",   // 68 hedgehog
  "Diam",   // 69 diamond_suit
  "Spde",   // 70 spade_suit
  "Piza",   // 71 pizza
  "Luck",   // 72 four_leaf_clover
  "Cld",    // 73 cloud
  "Rckt",   // 74 rocket
  "HFC",    // 75 passport_control
  "Star",   // 76 eight_spoked_asterisk
  "Sig",    // 77 signal_strength
  "Beer",   // 78 beer
  // Extended set (EmojiSpritesExt.h), in Meck-P4 picker order
  "BlHt",   // 79 light_blue_heart
  "Haha",   // 80 laughing
  "Jean",   // 81 jeans
  "Fire",   // 82 fire
  "Suny",   // 83 sun
  "Cool",   // 84 sunglasses
  "Bech",   // 85 beach
  "Spud",   // 86 potato
  "Pick",   // 87 hammer_pick
  "Peng",   // 88 penguin
  "Fox",    // 89 fox
  "Bat",    // 90 bat
  "Flop",   // 91 floppy
  "Lift",   // 92 elevator
  "Cuke",   // 93 cucumber
  "Preg",   // 94 pregnant_man
  "Talk",   // 95 speaking_head
  "Fone",   // 96 phone
  "Dog",    // 97 dog
  "Lady",   // 98 ladybug
  "Pin",    // 99 pushpin
  "Owl",    // 100 owl
  "Snek",   // 101 snake
  "Rdio",   // 102 radio
  "Badg",   // 103 badger
  "Ninj",   // 104 ninja
  "Gira",   // 105 giraffe
  "Disg",   // 106 disguised
  "Disc",   // 107 mirror_ball
  "Plne",   // 108 airplane
  "8bal",   // 109 eight_ball
  "Snow",   // 110 mountain_snow
  "Spid",   // 111 spider
  "Link",   // 112 link
  "Rulr",   // 113 ruler
  "Sat",    // 114 satellite_orbit
  "Towr",   // 115 tokyo_tower
  "Whal",   // 116 whale
  "Loli",   // 117 lollipop
  "Mail",   // 118 email
  "Shrk",   // 119 shark
  "Fenc",   // 120 fencer
  "Fist",   // 121 fist
  "Spkr",   // 122 speaker
  "Flsh",   // 123 flushed
  "Worm",   // 124 worm
  "Ogre",   // 125 ogre
  "Oran",   // 126 orangutan
  "Film",   // 127 clapper
  "Dolf",   // 128 dolphin
  "Para",   // 129 parachute
  "Beet",   // 130 beetle
  "Ox",     // 131 ox
  "BunF",   // 132 rabbit_face
  "Hamr",   // 133 hammer
  "Recy",   // 134 recycle
  "OrHt",   // 135 orange_heart
  "Hit",    // 136 direct_hit
  "Joy",    // 137 joystick
  "Prrt",   // 138 parrot
  "Ant",    // 139 ant
  "Blsm",   // 140 cherry_blossom
  "Cndl",   // 141 candle
  "UFO",    // 142 flying_saucer
  "Jokr",   // 143 joker
  "Bran",   // 144 brain
  "Vulc",   // 145 vulcan
  "Gori",   // 146 gorilla
  "Cup",    // 147 trophy
  "Bun",    // 148 rabbit
  "Pie",    // 149 pie
  "Boom",   // 150 collision
  "Rock",   // 151 rock
  "City",   // 152 night_stars
  "CatL",   // 153 cat_joy
  "Dead",   // 154 skull_face
  "Cycl",   // 155 cyclone
  "Onsn",   // 156 hot_springs
  "Spy",    // 157 detective
  "Hphn",   // 158 headphone
  "Sail",   // 159 sailboat
  "Str",    // 160 star
  "Bomb",   // 161 bomb
  "Orng",   // 162 tangerine
  "Turk",   // 163 turkey
  "Roos",   // 164 rooster
  "Wtch",   // 165 watch
  "Frwn",   // 166 slight_frown
  "Hapy",   // 167 grinning_face
  "Smil",   // 168 smile
  "Wink",   // 169 wink
  "HtEy",   // 170 heart_eyes
  "Hmm",    // 171 thinking
  "ROFL",   // 172 rofl
  "Smrk",   // 173 smirk
  "Meh",    // 174 neutral
  "Angr",   // 175 angry
  "Eek",    // 176 scream
  "Zzz",    // 177 sleeping
  "Prty",   // 178 party
  "Salu",   // 179 salute
  "Melt",   // 180 melting
  "Kiss",   // 181 kiss
  "Pray",   // 182 pray
  "Clap",   // 183 clap
  "Hi",     // 184 wave
  "OK",     // 185 ok_hand
  "Flex",   // 186 muscle
  "No",     // 187 thumbsdown
  "Eyes",   // 188 eyes
  "Sprk",   // 189 sparkles
  "Tada",   // 190 tada
  "Yes",    // 191 check
  "X",      // 192 cross_mark
  "Warn",   // 193 warning
  "Poop",   // 194 poop
  "Fish",   // 195 fish
  "TFsh",   // 196 tropical_fish
  "Puff",   // 197 blowfish
  "Spou",   // 198 spouting_whale
  "Seal",   // 199 seal
  "Prwn",   // 200 shrimp
  "Sqid",   // 201 squid
  "Lobs",   // 202 lobster
  "Crab",   // 203 crab
  "Octo",   // 204 octopus
  "Jely",   // 205 jellyfish
  "Shel",   // 206 spiral_shell
  "Drop",   // 207 sweat_droplets
  "Book",   // 208 books
  "Gear",   // 209 gear
  "What",   // 210 question
  "Find",   // 211 magnifier
  "Chat",   // 212 speech_balloon
  "Stop",   // 213 stopwatch
  "Crys",   // 214 crystal_ball
  "Park",   // 215 national_park
  "Zomb",   // 216 zombie
  "Lock",   // 217 lock
  "Chkn",   // 218 chicken
  "Scrw",   // 219 screwdriver
  "Alrm",   // 220 alarm_clock
  "Bskt",   // 221 basketball
  "Mapl",   // 222 maple_leaf
  "Pill",   // 223 pill
  "Baln",   // 224 balloon
  "Surf",   // 225 water_wave
  "Comp",   // 226 compass
  "Merp",   // 227 merperson
  "Nerd",   // 228 nerd_face
  "Satn",   // 229 ringed_planet
  "Tree",   // 230 deciduous_tree
  "Begn",   // 231 beginner
  "Hut",    // 232 hut
  "Boo",    // 233 ghost
  "Bana",   // 234 banana
  "Srfr",   // 235 surfer
  "LtRt",   // 236 left_right_arrow
  "Case",   // 237 luggage
  "Sunf",   // 238 sunflower
  "Cact",   // 239 cactus
};

// Emoji shown at each picker position: the faces together first, then the rest.
// The numbers are the positions in EMOJI_LABELS. Those can't be reordered
// themselves, as saved messages hold the first 79 by number.
static const uint8_t EMOJI_PICKER_ORDER[EMOJI_TOTAL] PROGMEM = {
  // Faces
  0, 1, 2, 3, 4, 5, 6, 7, 80, 84, 106, 123, 166, 167, 168,
  169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 179, 180, 181, 228,
  // Everything else
  8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
  23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37,
  38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52,
  53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67,
  68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 81, 82, 83,
  85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99,
  100, 101, 102, 103, 104, 105, 107, 108, 109, 110, 111, 112, 113, 114, 115,
  116, 117, 118, 119, 120, 121, 122, 124, 125, 126, 127, 128, 129, 130, 131,
  132, 133, 134, 135, 136, 137, 138, 139, 140, 141, 142, 143, 144, 145, 146,
  147, 148, 149, 150, 151, 152, 153, 154, 155, 156, 157, 158, 159, 160, 161,
  162, 163, 164, 165, 182, 183, 184, 185, 186, 187, 188, 189, 190, 191, 192,
  193, 194, 195, 196, 197, 198, 199, 200, 201, 202, 203, 204, 205, 206, 207,
  208, 209, 210, 211, 212, 213, 214, 215, 216, 217, 218, 219, 220, 221, 222,
  223, 224, 225, 226, 227, 229, 230, 231, 232, 233, 234, 235, 236, 237,
  238, 239,
};

struct EmojiPicker {
  int cursor;
  int scrollRow;
  
  EmojiPicker() : cursor(0), scrollRow(0) {}
  
  void reset() { cursor = 0; scrollRow = 0; }
  
  void ensureVisible() {
    int cursorRow = cursor / EMOJI_PICKER_COLS;
    if (cursorRow < scrollRow) scrollRow = cursorRow;
    else if (cursorRow >= scrollRow + EMOJI_PICKER_VISIBLE_ROWS)
      scrollRow = cursorRow - EMOJI_PICKER_VISIBLE_ROWS + 1;
    int maxScroll = EMOJI_PICKER_TOTAL_ROWS - EMOJI_PICKER_VISIBLE_ROWS;
    if (maxScroll < 0) maxScroll = 0;
    if (scrollRow > maxScroll) scrollRow = maxScroll;
    if (scrollRow < 0) scrollRow = 0;
  }
  
  // Returns the picked emoji's number + 1, -1 for cancel, 0 for no action
  int handleInput(char key) {
    int row = cursor / EMOJI_PICKER_COLS;
    int col = cursor % EMOJI_PICKER_COLS;
    
    switch (key) {
      case 'w': case 'W': case 0xF2:
        if (row > 0) {
          cursor -= EMOJI_PICKER_COLS;
        } else {
          // Wrap to last row, same column
          int target = (EMOJI_PICKER_TOTAL_ROWS - 1) * EMOJI_PICKER_COLS + col;
          cursor = (target >= EMOJI_TOTAL) ? EMOJI_TOTAL - 1 : target;
        }
        break;
      case 's': case 'S': case 0xF1:
        if (cursor + EMOJI_PICKER_COLS < EMOJI_TOTAL) {
          cursor += EMOJI_PICKER_COLS;
        } else if (row < EMOJI_PICKER_TOTAL_ROWS - 1) {
          cursor = EMOJI_TOTAL - 1;
        } else {
          // Wrap to first row, same column
          cursor = col;
        }
        break;
      case 'a': case 'A':
        if (cursor > 0) cursor--;
        break;
      case 'd': case 'D':
        if (cursor + 1 < EMOJI_TOTAL) cursor++;
        break;
      case '\r':
        ensureVisible();
        return pgm_read_byte(&EMOJI_PICKER_ORDER[cursor]) + 1;
      case KEY_CANCEL: case KB_KEY_EMOJI:
        return -1;
      default:
        return 0;
    }
    ensureVisible();
    return 0;
  }
  
  void draw(DisplayDriver& display) {
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.setColor(DisplayDriver::GREEN);
    display.print("Select Emoji");
    
    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, 11, display.width(), 1);
    
    display.setTextSize(0);
    
    int startY = 14;
    int scrollBarW = 4;
    int gridW = display.width() - scrollBarW - 1;
    int cellW = gridW / EMOJI_PICKER_COLS;
    int footerHeight = 14;
    int gridH = display.height() - startY - footerHeight;
    int cellH = gridH / EMOJI_PICKER_VISIBLE_ROWS;
    
    for (int vr = 0; vr < EMOJI_PICKER_VISIBLE_ROWS; vr++) {
      int absRow = scrollRow + vr;
      if (absRow >= EMOJI_PICKER_TOTAL_ROWS) break;
      
      for (int col = 0; col < EMOJI_PICKER_COLS; col++) {
        int idx = absRow * EMOJI_PICKER_COLS + col;
        if (idx >= EMOJI_TOTAL) break;
        
        int emoji = pgm_read_byte(&EMOJI_PICKER_ORDER[idx]);
        int cx = col * cellW;
        int cy = startY + vr * cellH;
        
        if (idx == cursor) {
          display.setColor(DisplayDriver::LIGHT);
          display.drawRect(cx, cy, cellW, cellH);
          display.drawRect(cx + 1, cy + 1, cellW - 2, cellH - 2);
        }
        
        display.setColor(DisplayDriver::LIGHT);
        const uint8_t* sprite = emojiPickerSprite(emoji);
        if (sprite) {
          int spriteX = cx + (cellW - EMOJI_LG_W) / 2;
          int spriteY = cy + 1;
          display.drawXbm(spriteX, spriteY, sprite, EMOJI_LG_W, EMOJI_LG_H);
        }
        
        display.setColor(DisplayDriver::YELLOW);
        uint16_t labelW = display.getTextWidth(EMOJI_LABELS[emoji]);
        int labelX = cx + (cellW - (int)labelW) / 2;
        if (labelX < cx) labelX = cx;
        display.setCursor(labelX, cy + 14);
        display.print(EMOJI_LABELS[emoji]);
      }
    }
    
    // Scroll bar
    int sbX = display.width() - scrollBarW;
    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(sbX, startY, scrollBarW, gridH);
    
    if (EMOJI_PICKER_TOTAL_ROWS > EMOJI_PICKER_VISIBLE_ROWS) {
      int thumbH = (EMOJI_PICKER_VISIBLE_ROWS * gridH) / EMOJI_PICKER_TOTAL_ROWS;
      if (thumbH < 4) thumbH = 4;
      int maxScroll = EMOJI_PICKER_TOTAL_ROWS - EMOJI_PICKER_VISIBLE_ROWS;
      int thumbY = startY + (scrollRow * (gridH - thumbH)) / maxScroll;
      for (int y = thumbY + 1; y < thumbY + thumbH - 1; y++)
        display.drawRect(sbX + 1, y, scrollBarW - 2, 1);
    } else {
      for (int y = startY + 1; y < startY + gridH - 1; y++)
        display.drawRect(sbX + 1, y, scrollBarW - 2, 1);
    }
    
    // Footer
    display.setTextSize(1);
    int footerY = display.height() - 12;
    display.setColor(DisplayDriver::LIGHT);
    display.drawRect(0, footerY - 2, display.width(), 1);
    display.setCursor(0, footerY);
    display.setColor(DisplayDriver::YELLOW);
    display.print("WASD:Nav Ent:Pick");
    const char* ct = "$:Back";
    display.setCursor(display.width() - display.getTextWidth(ct) - 2, footerY);
    display.print(ct);
  }
};