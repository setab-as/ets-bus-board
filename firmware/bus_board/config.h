// Board settings (safe to commit). Wi-Fi and keys live in secrets.h.
#pragma once

// Which way your bus goes: the GTFS direction_id (0 or 1, "all" for both).
// The page from server.py shows each direction's destination.
#define DIRECTION "0"

// Minutes it takes to walk to the stop, for the "when to leave" bar.
#define WALK_MIN 5

// Auto screen schedule, in minutes after midnight (Edmonton time).
#define BUS_FROM (6 * 60)            // bus times from 6:00...
#define BUS_TO (8 * 60 + 30)         // ...to 8:30
#define BUS_WEEKDAYS_ONLY true
#define NIGHT_FROM (23 * 60)         // dimmed clock from 23:00...
#define NIGHT_TO (6 * 60)            // ...to 6:00

#define TZ_INFO "<-06>6"  // Alberta time: UTC-6 all year, no clock changes (like Saskatchewan)

// Screen
#define ROTATION 3            // landscape, USB port on the left
#define BRIGHTNESS_DAY 230    // 0..255
#define BRIGHTNESS_NIGHT 8

// How often to fetch (ms)
#define BUS_REFRESH_ACTIVE 20000      // while bus times are on screen or soon
#define BUS_REFRESH_IDLE (5 * 60000)  // the rest of the day
#define WEATHER_REFRESH (10 * 60000)

#define TAP_OVERRIDE_MS (2 * 60000)   // a tap switches screens for 2 minutes
#define SOON_WINDOW_MIN 180           // further out than this, show clock times

// Touch calibration: raw readings at the screen edges.
#define TOUCH_X_MIN 200
#define TOUCH_X_MAX 3900
#define TOUCH_Y_MIN 240
#define TOUCH_Y_MAX 3800
