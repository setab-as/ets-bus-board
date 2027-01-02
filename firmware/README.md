# Board firmware

For the ELEGOO 2.8" ESP32 display (E32R28T, a "Cheap Yellow Display" type board).

- `bus_board/`: the real thing. Bus times, clock and weather from the cloud server, and
  Spotify's Now Playing (`music.ino`), switching by time of day like the mock. Music that is
  playing also beats the night clock. A tap goes to the home screen (`screen_home.ino`),
  which has an icon for each screen.
- `spotify_login.py`: gives the board its own Spotify sign-in (run once).
- `screen_test/`: colour bars and a touch dot, for checking the hardware.

## Setup (once)

1. Install [Arduino CLI](https://arduino.github.io/arduino-cli/), then:

   ```
   arduino-cli config add board_manager.additional_urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
   arduino-cli core install esp32:esp32@3.3.12
   arduino-cli lib install TFT_eSPI@2.5.43 XPT2046_Touchscreen ArduinoJson TJpg_Decoder "Adafruit GFX Library" U8g2_for_Adafruit_GFX
   ```

   On Windows, keep Arduino's folders on a path without spaces (`C:\arduino\...`):
   some ESP32 build steps break on a space in the user folder name.

2. Copy `bus_board/secrets.example.h` to `bus_board/secrets.h` and fill it in:
   Wi-Fi, your Vercel address (`API_BASE`), the board key and an update password.
   Git ignores `secrets.h`.

3. For Now Playing: connect Spotify in the mock first (see the main
   [README](../README.md#2-try-the-mock)), because the board uses the same Spotify app.
   Then stop the mock server, run `python firmware/spotify_login.py`
   and approve the board in the browser. It adds the board's Spotify sign-in to
   `secrets.h`. Without it, the music screen stays off.

## Build and upload over USB

```
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs --build-path C:\arduino\build\bus_board bus_board
arduino-cli upload -p COM3 --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs --input-dir C:\arduino\build\bus_board
```

`min_spiffs` gives the program 1.9 MB with room for Wi-Fi updates. Keep it: the
memory layout can only be changed over USB.

## Upload over Wi-Fi

After the first USB upload, the board takes updates over Wi-Fi (Windows Firewall has
to allow `espota.exe` on private networks). Use the `OTA_PASSWORD` from `secrets.h`:

```
<Arduino data folder>\packages\esp32\hardware\esp32\3.3.12\tools\espota.exe -i <board IP> -p 3232 --auth=<OTA_PASSWORD> -f C:\arduino\build\bus_board\bus_board.ino.bin
```

The board prints its IP on the USB serial log at start-up.

## Log over Wi-Fi

The board also sends its log to port 23 on your home network, so you can check
it while it's on the wall: `telnet <board IP>` (or any TCP client). It shows
fetch results, screen changes, memory, and why the board last restarted. Nothing secret is
logged. It also takes a few commands:

- `art` sends the stored album cover as hex rows.
- `led` lights the back LED red, green, then blue for 36 s to check its wiring.
- `white` lights the back LED white for 2 minutes. If it looks tinted on your wall, try
  other strengths for red, green and blue in percent, e.g. `white 100 90 80`, then put the
  best ones in `config.h` (`GLOW_BALANCE_R`, `_G`, `_B`).

## Home screen, timer and touch

The rules for what a tap opens and how long it stays are in `screens.h`. Bus times, Now
Playing and the timer stay open until someone goes home, and nothing comes up over them. The
home screen gives way after `HOME_MS` (2 minutes), or as soon as music starts or bus times
are due. If music was already on, it goes back to Now Playing after `HOME_MUSIC_MS` (15
seconds). The clock is where the board rests, so it only stays until the time of day or the
music calls for another screen. Without a Spotify sign-in, the Music icon is left out.

The board still restarts at 4 am to free memory, unless music or a timer is on. An app that
was left open then gives way to the clock.

The timer screen (`timer_screen.ino`, with its rules in `countdown.h`) has a keypad on the
right. To go home, tap beside the keypad, above Start. A timer that is running, paused or
flashing keeps the screen until you reset or stop it. The home and timer screens look the
same in every `LOOK`.

If the keypad picks the wrong keys, line touch up with the screen: watch the log while you
tap close to each edge. Each tap shows as `tap at 12,229 (raw 340,3650)`. Put the raw
readings at the left, right, top and bottom edges in `config.h` (`TOUCH_X_MIN`, `TOUCH_X_MAX`,
`TOUCH_Y_MIN`, `TOUCH_Y_MAX`).

## Look

`LOOK` in `bus_board/config.h` picks the look:

- `LOOK_PLAIN`: white on black with large words, a solid colour for the leave bar, and the
  moving weather behind the whole clock screen (`plain_look.ino`).
- `LOOK_NEW`: the new theme, dark and glossy (`new_theme.ino`).
- `LOOK_ORIGINAL`: the original flat one.

The first two use smooth-edged letters stored in flash (`smooth_fonts.h`, made by
`make_fonts.py`) and work out their gradients while drawing, so they need no extra memory.
The log's `slowest draw` shows how long a screen takes to draw.

## Display and memory notes

The screen only shows the right colours with TFT_eSPI's `ILI9341_2` driver (see
`build_opt.h`). LovyanGFX and the plain ILI9341/ST7789 drivers gave shifted colours.

Memory is tight (no PSRAM): HTTPS needs about 50 KB free. The screen is drawn in
320x40 strips and the album art buffer is 140x140, which leaves ~110 KB free. Drawing
in taller strips or keeping a bigger art buffer makes every fetch fail with
"SSL - Memory allocation failed".

Two secure connections don't fit at once. The board keeps its connection to Spotify open
between checks, which is much quicker than a new one each time, and closes it before any
other download (`spotifyClose()`) or when memory gets tight. The log shows how many
requests shared a connection and how long they took.

Settings that aren't secret (direction, walk time, screen schedule, brightness, time
zone) are in `bus_board/config.h`. Alberta is on UTC-6 all year.

Song titles in Korean, Japanese or Chinese are drawn with the GNU Unifont pixel
fonts from U8g2_for_Adafruit_GFX (`wide_text.ino`): every common Hangul syllable,
kana, about 3,450 kanji and 900 more simplified Chinese characters.
