// Cardputer Timer: a countdown timer and stopwatch for the M5Stack Cardputer.
//
// Copyright (c) 2026 Martynas Jocius
// SPDX-License-Identifier: MIT
//
// Modes (M switches while not running):
//   COUNTDOWN  counts down from a set time and plays a chime at 0:00
//   STOPWATCH  counts up from 0:00
//
// Keys:
//   Enter/Space  start / pause / resume
//   Del          reset
//   0-9          countdown: type the minutes while stopped ("1","5" -> 15:00)
//   ; / .        countdown: +1 / -1 minute (the up/down arrow keys, no Fn)
//   / / ,        countdown: +5 / -5 minutes (the right/left arrow keys, no Fn)
//   C            minute chime on/off: a short tone each full minute of running
//   - / =        volume down / up
//   [ / ]        screen brightness down / up
//   B            preview the alarm sound
//   R            rotate the screen 90 degrees
// Mode, chime, volume, brightness and rotation persist across reboots.

#include <M5Cardputer.h>
#include <Preferences.h>

template <typename T, size_t N>
constexpr int countOf(const T (&)[N]) { return (int)N; }

enum class Mode { Countdown, Stopwatch };
enum class State { Stopped, Running, Paused, Done };  // Done: countdown only

static Mode mode = Mode::Countdown;
static State state = State::Stopped;
static uint32_t lastTickMs = 0;

// Countdown
static constexpr uint16_t kDefaultMinutes = 2;
static constexpr uint16_t kMaxMinutes = 99;
static uint16_t setMinutes = kDefaultMinutes;  // chosen duration
static uint32_t remainingMs = 0;               // time left while running/paused
static bool typing = false;                    // a digit was typed since the last stop

// Running time since the last fresh start, excluding pauses. This is the
// stopwatch's display value and drives the minute chime in both modes.
static uint32_t runMs = 0;

// Countdown's small "total" readout: time since the timer was last started
// from the stopped state. It freezes while paused, but keeps running after the
// countdown finishes and after a reset; only the next fresh start resets it.
static bool elapsedActive = false;
static uint32_t elapsedStartMs = 0;  // shifted forward by the length of each pause
static uint32_t pausedAtMs = 0;

static bool minuteChime = false;
static uint32_t lastChimeMinute = 0;

static uint8_t rotation = 0;  // 0 = landscape on the Cardputer-ADV
static Preferences prefs;

// Parent must be &M5.Display, not &M5Cardputer.Display: the latter is a
// reference member that is not yet bound during static initialization, so the
// canvas would get a null parent and crash on the first pushSprite().
static M5Canvas canvas(&M5.Display);

// ---- Colours ---------------------------------------------------------------
// Each mode has its own digit colour, used both before starting and while
// running. The two are matched in perceived lightness (CIE L* ~73) so that
// switching modes does not look like a brightness change.
static constexpr uint16_t kSlate = 0x95BC;   // countdown, rgb(150,180,230)
static constexpr uint16_t kYellow = 0xCDAA;  // stopwatch, rgb(200,180,80)
static constexpr uint16_t kCoral = 0xFBEA;   // countdown finished, rgb(255,127,80)

static uint16_t modeColor() { return mode == Mode::Countdown ? kSlate : kYellow; }

// ---- Sound -----------------------------------------------------------------
// Speaker.tone() defaults to a square wave, which sounds harsh. A sine
// wavetable gives a much softer tone.
static uint8_t sineWave[64];

static void buildSineWave() {
    for (int i = 0; i < countOf(sineWave); i++) {
        sineWave[i] = (uint8_t)(128 + 127 * sinf(2.0f * PI * i / countOf(sineWave)));
    }
}

static void playNote(float freq, uint32_t ms) {
    M5Cardputer.Speaker.tone(freq, ms, -1, true, sineWave, sizeof(sineWave));
}

// Note sequences: {frequency Hz, duration ms}; frequency 0 is a rest.
// Notes: C6=1047 D6=1175 E6=1319 G6=1568 A6=1760 C7=2093. The small speaker
// is much quieter below ~1 kHz.
struct Note { uint16_t freq; uint16_t ms; };

// The alarm played when the countdown finishes.
static const Note kAlarm[] = {
    {1047, 140}, {1319, 140}, {1568, 140}, {2093, 400},  // rising C-E-G-C
};

// The minute chime: one short note, as loud as the alarm.
static const Note kChime[] = { {1568, 300} };  // G6

// Non-blocking sequence player shared by the alarm and the chime.
static const Note* seq = nullptr;
static int seqLen = 0;
static int seqPos = -1;  // -1 = not playing
static uint32_t nextNoteMs = 0;

template <size_t N>
static void playSequence(const Note (&notes)[N]) {
    seq = notes;
    seqLen = (int)N;
    seqPos = 0;
    nextNoteMs = millis();
}

static bool soundPlaying() { return seqPos >= 0; }

static void stopSound() {
    seqPos = -1;
    M5Cardputer.Speaker.stop();
}

static void updateSound() {
    if (seqPos < 0 || (int32_t)(millis() - nextNoteMs) < 0) return;
    if (seqPos >= seqLen) {
        seqPos = -1;
        return;
    }
    const Note& n = seq[seqPos++];
    if (n.freq) playNote(n.freq, n.ms);
    nextNoteMs += n.ms + 30;  // a short gap keeps notes from smearing together
}

// ---- Volume and brightness -------------------------------------------------
static const uint8_t kVolumeLevels[] = {8, 16, 32, 48, 72, 104, 144, 200};
static constexpr int kDefaultVolumeIdx = 3;
static int volumeIdx = kDefaultVolumeIdx;

static const uint8_t kBrightLevels[] = {10, 20, 40, 64, 96, 128, 192, 255};
static constexpr int kDefaultBrightIdx = 5;
static int brightIdx = kDefaultBrightIdx;

static void applyVolume() { M5Cardputer.Speaker.setVolume(kVolumeLevels[volumeIdx]); }
static void applyBrightness() { M5Cardputer.Display.setBrightness(kBrightLevels[brightIdx]); }

// Level bar (VOL or BRI), shown briefly in the top-left corner after a change.
static const char* barLabel = "";
static int barLevel = 0;
static int barCount = 0;
static uint32_t barShownUntil = 0;

static void showBar(const char* label, int level, int count) {
    barLabel = label;
    barLevel = level;
    barCount = count;
    barShownUntil = millis() + 1500;
}

static bool barVisible() { return (int32_t)(barShownUntil - millis()) > 0; }

// ---- Battery ---------------------------------------------------------------
// The Cardputer has no battery-management chip: the level is estimated from
// the battery voltage alone, polled every few seconds because it changes
// slowly and the ADC reading is noisy. While charging, the charger holds the
// battery at ~4.2 V, so the estimate reads 100% regardless of the real charge.
//
// Charging itself cannot be detected, but a connection to a computer can:
// the ESP32-S3's USB interface sees the host's USB traffic. While connected,
// the indicator shows "USB" instead of the misleading 100%. (Wall chargers and
// power banks send no USB traffic, so they still show the voltage estimate.)
static int batteryLevel = -1;  // percent, -1 = unknown
static uint32_t lastBatteryPollMs = 0;
static uint32_t lastUsbSeenMs = 0;
static bool usbSeen = false;

static void pollBattery() {
    if (HWCDC::isPlugged()) {
        usbSeen = true;
        lastUsbSeenMs = millis();
    }
    if (lastBatteryPollMs != 0 && millis() - lastBatteryPollMs < 5000) return;
    lastBatteryPollMs = millis();
    batteryLevel = M5.Power.getBatteryLevel();
}

// The connection check can briefly drop out on a healthy link, so treat USB as
// connected until it has been absent for a couple of seconds.
static bool usbConnected() {
    return usbSeen && millis() - lastUsbSeenMs < 2000;
}

// ---- Timer logic -----------------------------------------------------------
// Leaving the paused state: let the total readout continue from where it froze.
static void unfreezeTotal() {
    if (state == State::Paused) elapsedStartMs += millis() - pausedAtMs;
}

static uint32_t totalElapsedMs() {
    return (state == State::Paused ? pausedAtMs : millis()) - elapsedStartMs;
}

static void resetTimer() {
    unfreezeTotal();
    state = State::Stopped;
    remainingMs = (uint32_t)setMinutes * 60000UL;
    runMs = 0;
    lastChimeMinute = 0;
    typing = false;
}

static void startOrPause() {
    if (state == State::Running) {
        state = State::Paused;
        pausedAtMs = millis();
        return;
    }
    if (mode == Mode::Countdown && remainingMs == 0) return;
    if (state == State::Stopped) {  // a fresh start, not a resume
        runMs = 0;
        lastChimeMinute = 0;
        elapsedActive = true;
        elapsedStartMs = millis();
    }
    unfreezeTotal();
    state = State::Running;
    lastTickMs = millis();
    typing = false;
}

static void tick() {
    if (state != State::Running) return;
    uint32_t now = millis();
    uint32_t dt = now - lastTickMs;
    lastTickMs = now;
    runMs += dt;

    if (mode == Mode::Countdown) {
        if (dt >= remainingMs) {
            remainingMs = 0;
            state = State::Done;
            stopSound();
            playSequence(kAlarm);
            return;  // the alarm replaces the minute chime at the end
        }
        remainingMs -= dt;
    }

    uint32_t minute = runMs / 60000UL;
    if (minute > lastChimeMinute) {
        lastChimeMinute = minute;
        if (minuteChime && !soundPlaying()) playSequence(kChime);
    }
}

// ---- Drawing ---------------------------------------------------------------
static void applyRotation() {
    M5Cardputer.Display.setRotation(rotation);
    canvas.deleteSprite();
    canvas.createSprite((int)M5Cardputer.Display.width(), (int)M5Cardputer.Display.height());
}

// Formats seconds as MM:SS, or H:MM:SS from one hour up.
static void formatTime(char* out, size_t n, uint32_t secs) {
    if (secs >= 3600) {
        snprintf(out, n, "%u:%02u:%02u", (unsigned)(secs / 3600),
                 (unsigned)(secs / 60 % 60), (unsigned)(secs % 60));
    } else {
        snprintf(out, n, "%02u:%02u", (unsigned)(secs / 60), (unsigned)(secs % 60));
    }
}

static void useSmallFont(uint16_t color, textdatum_t datum) {
    canvas.setFont(&fonts::Font0);
    canvas.setTextSize(1);
    canvas.setTextColor(color);
    canvas.setTextDatum(datum);
}

static void drawDigits(int w, int h) {
    // Countdown rounds up so that a fresh 2:00 timer shows 2:00, not 1:59.
    char buf[16];
    uint32_t secs = mode == Mode::Countdown ? (remainingMs + 999) / 1000 : runMs / 1000;
    formatTime(buf, sizeof(buf), secs);

    uint16_t color = modeColor();
    if (state == State::Paused) color = TFT_LIGHTGREY;
    if (state == State::Done) color = kCoral;

    canvas.setFont(&fonts::Font7);  // 7-segment digits, 48 px tall
    canvas.setTextSize(w >= 200 ? 1.0f : 0.7f);
    canvas.setTextColor(color);
    canvas.setTextDatum(middle_center);
    canvas.drawString(buf, w / 2, h / 2 - 8);
}

static void drawHints(int w, int h) {
    const char* hint = "";
    switch (state) {
        case State::Stopped:
            hint = mode == Mode::Countdown ? "Enter start | 0-9 or arrows: minutes"
                                           : "Enter start | Del reset";
            break;
        case State::Running: hint = "Enter=pause  Del=reset"; break;
        case State::Paused:  hint = "PAUSED  Enter=resume  Del=reset"; break;
        case State::Done:    hint = "DONE  any key"; break;
    }
    useSmallFont(TFT_DARKGREY, middle_center);
    canvas.drawString(hint, w / 2, h - 10);
    if (state == State::Stopped) {
        canvas.drawString(minuteChime ? "M mode | C chime:ON | -/= vol | B test"
                                      : "M mode | C chime:off | -/= vol | B test",
                          w / 2, h - 22);
        canvas.drawString("[/] brightness | R rotate", w / 2, h - 34);
    }
}

// Battery icon in the top-right corner: a lightning bolt and "USB" while
// connected to a computer, otherwise the fill level and percentage.
static void drawBattery(int w) {
    const int bw = 20, bh = 10, y = 5;
    int x = w - bw - 8;
    bool usb = usbConnected();
    if (!usb && batteryLevel < 0) return;

    int pct = batteryLevel < 0 ? 0 : (batteryLevel > 100 ? 100 : batteryLevel);
    uint16_t c = usb ? TFT_DARKGREY
                     : (pct <= 15 ? TFT_RED : (pct <= 35 ? TFT_ORANGE : TFT_DARKGREY));

    canvas.drawRect(x, y, bw, bh, c);
    canvas.fillRect(x + bw, y + 3, 2, bh - 6, c);  // terminal nub

    char txt[6];
    if (usb) {
        // Lightning bolt: two triangles meeting in the middle of the icon.
        int cx = x + bw / 2;
        canvas.fillTriangle(cx + 2, y + 1, cx - 3, y + 5, cx + 1, y + 5, kYellow);
        canvas.fillTriangle(cx - 1, y + 4, cx + 3, y + 4, cx - 2, y + bh - 2, kYellow);
        snprintf(txt, sizeof(txt), "USB");
    } else {
        int fill = (bw - 4) * pct / 100;
        if (fill > 0) canvas.fillRect(x + 2, y + 2, fill, bh - 4, c);
        snprintf(txt, sizeof(txt), "%d%%", pct);
    }
    useSmallFont(c, middle_right);
    canvas.drawString(txt, x - 4, y + bh / 2);
}

// Top-left: the VOL/BRI bar right after a change, otherwise the mode name.
// Top-centre (countdown only): the total time since the last fresh start.
static void drawTopBar(int w) {
    if (barVisible()) {
        useSmallFont(TFT_CYAN, top_left);
        canvas.drawString(barLabel, 6, 6);
        for (int i = 0; i < barCount; i++) {
            int x = 30 + i * 10;
            if (i <= barLevel) canvas.fillRect(x, 6, 7, 8, TFT_CYAN);
            else canvas.drawRect(x, 6, 7, 8, TFT_DARKGREY);
        }
        return;  // the bar can overlap the total readout, so hide it meanwhile
    }

    useSmallFont(modeColor(), top_left);
    canvas.drawString(mode == Mode::Countdown ? "COUNTDOWN" : "STOPWATCH", 6, 6);

    if (mode == Mode::Countdown && elapsedActive) {
        char t[16], total[24];
        formatTime(t, sizeof(t), totalElapsedMs() / 1000);
        snprintf(total, sizeof(total), "total %s", t);
        useSmallFont(TFT_DARKGREY, top_center);
        canvas.drawString(total, w / 2, 6);
    }
}

static void render() {
    int w = canvas.width(), h = canvas.height();
    canvas.fillScreen(TFT_BLACK);
    drawDigits(w, h);
    drawHints(w, h);
    drawBattery(w);
    drawTopBar(w);
    canvas.pushSprite(0, 0);
}

// ---- Input -----------------------------------------------------------------
// Applies the arrow and digit keys to the countdown duration.
static void editCountdownMinutes(const std::vector<char>& keys) {
    for (char c : keys) {
        if (c >= '0' && c <= '9') {
            uint16_t d = c - '0';
            // Digits shift in from the right, keeping at most two.
            setMinutes = typing ? (setMinutes * 10 + d) % 100 : d;
            typing = true;
        } else if (c == ';' || c == '.' || c == '/' || c == ',') {
            // Arrow keys: up/down = +/-1 minute, right/left = +/-5 minutes.
            int delta = c == ';' ? 1 : c == '.' ? -1 : c == '/' ? 5 : -5;
            setMinutes = (uint16_t)constrain((int)setMinutes + delta, 1, (int)kMaxMinutes);
            typing = false;
        }
    }
    remainingMs = (uint32_t)setMinutes * 60000UL;
}

static void handleKeys() {
    auto& kb = M5Cardputer.Keyboard;
    if (!kb.isChange() || !kb.isPressed()) return;
    auto ks = kb.keysState();

    if (state == State::Done) {  // any key dismisses the finished countdown
        stopSound();
        resetTimer();
        return;
    }

    if (kb.isKeyPressed('-') || kb.isKeyPressed('=')) {
        int delta = kb.isKeyPressed('=') ? 1 : -1;
        volumeIdx = constrain(volumeIdx + delta, 0, countOf(kVolumeLevels) - 1);
        prefs.putUChar("vol", volumeIdx);
        applyVolume();
        showBar("VOL", volumeIdx, countOf(kVolumeLevels));
        playNote(1568, 120);  // a short sample at the new volume
        return;
    }

    if (kb.isKeyPressed('[') || kb.isKeyPressed(']')) {
        int delta = kb.isKeyPressed(']') ? 1 : -1;
        brightIdx = constrain(brightIdx + delta, 0, countOf(kBrightLevels) - 1);
        prefs.putUChar("bri", brightIdx);
        applyBrightness();
        showBar("BRI", brightIdx, countOf(kBrightLevels));
        return;
    }

    if (kb.isKeyPressed('b')) {
        if (soundPlaying()) stopSound();
        else playSequence(kAlarm);
        return;
    }

    if (kb.isKeyPressed('c')) {
        minuteChime = !minuteChime;
        prefs.putBool("chime", minuteChime);
        if (minuteChime) playSequence(kChime);  // let the user hear it
        return;
    }

    if (kb.isKeyPressed('r')) {
        rotation = (rotation + 1) % 4;
        prefs.putUChar("rot", rotation);
        applyRotation();
        return;
    }

    if (kb.isKeyPressed('m')) {
        if (state == State::Running) return;  // don't lose a running timer by accident
        mode = mode == Mode::Countdown ? Mode::Stopwatch : Mode::Countdown;
        prefs.putUChar("mode", (uint8_t)mode);
        resetTimer();
        return;
    }

    if (ks.enter || ks.space) {
        startOrPause();
        return;
    }

    if (ks.del) {
        resetTimer();
        return;
    }

    if (mode == Mode::Countdown && state == State::Stopped) {
        editCountdownMinutes(ks.word);
    }
}

// ---- Main ------------------------------------------------------------------
// Reads a stored index, falling back to the default if it is out of range.
static int loadIndex(const char* key, int def, int count) {
    int v = prefs.getUChar(key, def);
    return v < count ? v : def;
}

void setup() {
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);
    prefs.begin("timer", false);

    buildSineWave();
    volumeIdx = loadIndex("vol", kDefaultVolumeIdx, countOf(kVolumeLevels));
    applyVolume();

    brightIdx = loadIndex("bri", kDefaultBrightIdx, countOf(kBrightLevels));
    applyBrightness();

    rotation = loadIndex("rot", 0, 4);
    applyRotation();

    mode = prefs.getUChar("mode", 0) == 1 ? Mode::Stopwatch : Mode::Countdown;
    minuteChime = prefs.getBool("chime", false);

    resetTimer();
}

void loop() {
    M5Cardputer.update();
    pollBattery();
    handleKeys();
    tick();
    updateSound();
    render();
    delay(20);
}
