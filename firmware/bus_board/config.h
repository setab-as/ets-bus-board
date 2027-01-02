// Board settings (safe to commit). Wi-Fi and keys live in secrets.h.
#pragma once

// Which way your bus goes: the GTFS direction_id (0 or 1, "all" for both).
// The page from server.py shows each direction's destination.
#define DIRECTION "0"

// Minutes it takes to walk to the stop, for the "when to leave" bar.
#define WALK_MIN 5

// Auto screen schedule, in minutes after midnight (Edmonton time).
#define BUS_FROM (7 * 60)            // bus times from 7:00...
#define BUS_TO (9 * 60)              // ...to 9:00
#define BUS_WEEKDAYS_ONLY true       // no bus screen on Saturday or Sunday
// Dimmed night clock. Friday and Saturday nights are weekend nights.
#define NIGHT_FROM (22 * 60)         // school nights from 22:00...
#define NIGHT_TO (7 * 60)            // ...to 7:00 on weekdays
#define NIGHT_FROM_WEEKEND (23 * 60) // weekend nights from 23:00...
#define NIGHT_TO_WEEKEND (10 * 60)   // ...to 10:00 on Saturday and Sunday

// Back LED glow onto the wall (bus countdown and album colour).
#define GLOW_ON true
#define GLOW_MAX 255  // brightness 0..255
// Strength of each LED colour in percent, so white looks white on the wall. Try values
// live with "white 100 90 80" in the network log, then put the best ones here.
#define GLOW_BALANCE_R 35  // this LED's red is strong and its green weak
#define GLOW_BALANCE_G 100
#define GLOW_BALANCE_B 50

#define TZ_INFO "<-06>6"  // Alberta time: UTC-6 all year, no clock changes (like Saskatchewan)

// Look of the screens.
#define LOOK_ORIGINAL 0  // the original flat look
#define LOOK_NEW 1       // the new theme, dark and glossy (new_theme.ino)
#define LOOK_PLAIN 2     // white on black with large words (plain_look.ino)
#define LOOK LOOK_PLAIN

// Screen
#define ROTATION 3            // landscape, USB port on the left
#define BRIGHTNESS_DAY 230    // 0..255
#define BRIGHTNESS_NIGHT 8

// How often to fetch (ms)
#define BUS_REFRESH_ACTIVE 20000      // while bus times are on screen or soon
#define BUS_REFRESH_IDLE (5 * 60000)  // the rest of the day
#define WEATHER_REFRESH (10 * 60000)
#define WEATHER_RETRY 60000           // after a failed weather fetch

#define HOME_MS (2 * 60000)           // the home screen gives way to the clock after 2 minutes
#define HOME_MUSIC_MS 15000           // and to Now Playing after 15 seconds, if music is already on
#define SOON_WINDOW_MIN 180           // further out than this, show clock times

// Touch calibration: raw readings at the screen edges, worked out from presses on known keys.
#define TOUCH_X_MIN 554
#define TOUCH_X_MAX 4064
#define TOUCH_Y_MIN 220
#define TOUCH_Y_MAX 3690
