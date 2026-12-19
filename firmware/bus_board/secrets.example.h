// Copy this file to secrets.h (git ignores it) and fill it in.
#pragma once

// Your home Wi-Fi. The board only works on 2.4 GHz, which your router
// broadcasts under the same name as 5 GHz.
#define WIFI_SSID "your network name"
#define WIFI_PASSWORD "your Wi-Fi password"

// Your Vercel deployment, which the board gets bus times and weather from.
#define API_BASE "https://your-project.vercel.app"

// Same value as BOARD_KEY in Vercel (and board_key.txt).
#define BOARD_KEY "paste the board key here"

// Password for Wi-Fi updates (any long random string).
#define OTA_PASSWORD "make up a long random string"

// Spotify, for Now Playing. Run `python firmware/spotify_login.py` to fill
// these in (leave them out to turn the music screen off).
// #define SPOTIFY_CLIENT_ID "..."
// #define SPOTIFY_REFRESH_TOKEN "..."
