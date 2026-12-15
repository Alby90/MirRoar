// MirRoar - headset options, shared by the Quest app (which owns and stores them) and the PC
// server (which can show and edit them while the headset is connected).
// To add an option: add an id to OptionId and a row to kOptions, then read opt[OPT_x] in the app.
// On the wire (C_OPTIONS / S_OPTIONS) options are UTF-8 text lines "key=value", so both sides
// ignore keys they don't know and keep defaults for keys they don't receive.
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

namespace mirroar {

enum OptionId {
    OPT_DESK_WIDTH,
    OPT_DESK_DEPTH,
    OPT_DESK_HEIGHT,
    OPT_DESK_SHIFT_X,
    OPT_DESK_SHIFT_Z,
    OPT_DESK_YAW,
    OPT_DESK_TILT,
    OPT_DESK_HOLD,
    OPT_DESK_STILL,
    OPT_DESK_MARGIN,
    OPT_DESK_LIFT,
    OPT_DESK_FORWARD,
    OPT_KEYS_POINTER_OFF,
    OPT_KEYS_HEIGHT,
    OPT_KEYS_MARGIN,
    OPT_KEYS_RELEASE,
    OPT_SCREEN_KEEP_SIZE,
    OPT_SCREEN_PUSH,
    OPT_SCREEN_BOOST,
    OPT_SCREEN_GLIDE,
    OPT_SCREEN_MAX_DIST,
    OPT_SCREEN_MIN_DIST,
    OPT_SCREEN_MIN_W,
    OPT_SCREEN_MAX_W,
    OPT_TOOLBAR_MODE,
    OPT_HAND_STYLE,
    OPT_HANDS_OVER,
    OPT_TOOLBAR_GAP,
    OPT_COUNT
};

struct OptionDef {
    const char* key;    // stable identifier (settings file and wire)
    const char* group;  // section title
    const char* label;
    float def, min, max, step;  // in internal units (meters, seconds)
    float shown;        // display = value * shown
    const char* unit;   // display unit; nullptr = on/off switch (or a choice, see below)
    int decimals;       // display decimals
    const char* choices = nullptr;  // "A|B|C": the value is the index of the choice
};

constexpr OptionDef kOptions[OPT_COUNT] = {
    // The desk window as placed; placing it again sets width (and depth with a controller) and
    // clears the position/rotation adjustments.
    {"desk_width", "Desk window", "Width", 0.75f, 0.2f, 1.6f, 0.01f, 100, "cm", 0},
    {"desk_depth", "Desk window", "Depth", 0.40f, 0.1f, 1.0f, 0.01f, 100, "cm", 0},
    {"desk_height", "Desk window", "Height (up / down)", 0.0f, -0.2f, 0.2f, 0.005f, 100, "cm", 1},
    {"desk_shift_x", "Desk window", "Left / right", 0.0f, -0.4f, 0.4f, 0.01f, 100, "cm", 0},
    {"desk_shift_z", "Desk window", "Forward / back", 0.0f, -0.4f, 0.4f, 0.01f, 100, "cm", 0},
    {"desk_yaw", "Desk window", "Rotation", 0.0f, -60.0f, 60.0f, 1.0f, 1, "deg", 0},
    {"desk_tilt", "Desk window", "Tilt (far edge up)", 0.0f, -30.0f, 30.0f, 1.0f, 1, "deg", 0},
    {"desk_hold", "Desk placement", "Hold still to confirm", 2.0f, 0.5f, 5.0f, 0.25f, 1, "s", 2},
    {"desk_still", "Desk placement", "Stillness tolerance", 0.025f, 0.01f, 0.06f, 0.005f, 100, "cm", 1},
    {"desk_margin", "Desk placement", "Extra width around the hands", 0.12f, 0.0f, 0.4f, 0.01f, 100, "cm", 0},
    {"desk_lift", "Desk placement", "Keys below the palms", 0.03f, 0.0f, 0.08f, 0.005f, 100, "cm", 1},
    {"desk_forward", "Desk placement", "Shift towards the fingers", 0.05f, -0.05f, 0.15f, 0.01f, 100, "cm", 0},
    {"keys_pointer_off", "Typing with hands", "Pointer off while the hands are on the keyboard", 1, 0, 1, 1, 1, nullptr, 0},
    {"keys_height", "Typing with hands", "Pointer-off height above the keys", 0.15f, 0.0f, 0.35f, 0.01f, 100, "cm", 0},
    {"keys_margin", "Typing with hands", "Pointer-off margin around the window", 0.03f, 0.0f, 0.15f, 0.01f, 100, "cm", 0},
    {"keys_release", "Typing with hands", "Pointer back after leaving", 0.25f, 0.0f, 1.0f, 0.05f, 1000, "ms", 0},
    {"screen_keep_size", "Screens", "Grow with distance (same apparent size)", 1, 0, 1, 1, 1, nullptr, 0},
    {"screen_push", "Screens", "Push / pull sensitivity (0 = off)", 2.5f, 0.0f, 8.0f, 0.25f, 1, "x", 2},
    {"screen_boost", "Screens", "Extra push for fast gestures", 1.5f, 0.0f, 6.0f, 0.25f, 1, "x", 2},
    {"screen_glide", "Screens", "Momentum after release (0 = off)", 0.35f, 0.0f, 2.0f, 0.05f, 1, "s", 2},
    {"screen_max_dist", "Screens", "Maximum distance", 20.0f, 3.0f, 50.0f, 1.0f, 1, "m", 0},
    {"screen_min_dist", "Screens", "Minimum distance (closest to you)", 0.5f, 0.3f, 3.0f, 0.05f, 100, "cm", 0},
    {"screen_min_width", "Screens", "Minimum width", 0.6f, 0.2f, 3.0f, 0.05f, 100, "cm", 0},
    {"screen_max_width", "Screens", "Maximum width", 8.0f, 1.0f, 80.0f, 0.5f, 1, "m", 1},
    {"toolbar_mode", "Hands & toolbar", "Toolbar under the screen", 0, 0, 2, 1, 1, nullptr, 0,
     "Auto-hide|Always shown|Hidden"},
    {"hand_style", "Hands & toolbar", "Hands", 0, 0, 3, 1, 1, nullptr, 0, "Model|Real (passthrough)|Skeleton|Hidden"},
    {"hands_over", "Hands & toolbar", "Hands and pointers over the screens", 1, 0, 1, 1, 1, nullptr, 0},
    {"toolbar_gap", "Hands & toolbar", "Toolbar distance below the move handle", 0.08f, 0.0f, 0.4f, 0.01f, 100, "cm", 0},
};

inline void defaultOptions(float* v) {
    for (int i = 0; i < OPT_COUNT; ++i) v[i] = kOptions[i].def;
}

inline float clampOption(int i, float x) {
    const OptionDef& d = kOptions[i];
    if (!(x == x)) return d.def;  // NaN
    if (d.step > 0) x = d.min + (float)(long)((x - d.min) / d.step + (x >= d.min ? 0.5f : -0.5f)) * d.step;
    if (x < d.step * 0.01f && x > -d.step * 0.01f) x = 0;  // no "-0" from rounding
    return x < d.min ? d.min : (x > d.max ? d.max : x);
}

inline int findOption(const char* key, size_t len) {
    for (int i = 0; i < OPT_COUNT; ++i)
        if (strlen(kOptions[i].key) == len && memcmp(kOptions[i].key, key, len) == 0) return i;
    return -1;
}

inline std::string encodeOptions(const float* v) {
    std::string s;
    char line[96];
    for (int i = 0; i < OPT_COUNT; ++i) {
        snprintf(line, sizeof(line), "%s=%g\n", kOptions[i].key, v[i]);
        s += line;
    }
    return s;
}

// Updates v[] with the known keys found in `text`; returns how many were set.
inline int decodeOptions(const char* text, size_t len, float* v) {
    int n = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && text[eol] != '\n') ++eol;
        size_t eq = pos;
        while (eq < eol && text[eq] != '=') ++eq;
        if (eq < eol) {
            int id = findOption(text + pos, eq - pos);
            if (id >= 0) {
                std::string num(text + eq + 1, eol - eq - 1);
                v[id] = clampOption(id, (float)strtod(num.c_str(), nullptr));
                ++n;
            }
        }
        pos = eol + 1;
    }
    return n;
}

// "2.25 s", "3.5 cm", "On"
// Label of choice n of a choice option ("" if out of range).
inline std::string optionChoice(int i, int n) {
    const char* c = kOptions[i].choices;
    for (int k = 0; c && *c; ++k) {
        const char* e = strchr(c, '|');
        size_t len = e ? (size_t)(e - c) : strlen(c);
        if (k == n) return std::string(c, len);
        c = e ? e + 1 : c + len;
    }
    return "";
}
inline bool isSwitch(int i) { return !kOptions[i].unit && !kOptions[i].choices; }

inline std::string formatOption(int i, float x) {
    const OptionDef& d = kOptions[i];
    if (d.choices) return optionChoice(i, (int)(x + 0.5f));
    if (!d.unit) return x >= 0.5f ? "On" : "Off";
    char buf[48];
    float shown = x * d.shown;
    float half = 0.5f;  // half of the last shown digit
    for (int k = 0; k < d.decimals; ++k) half *= 0.1f;
    if (shown < 0 && shown > -half) shown = 0;  // "-0.0" -> "0.0"
    snprintf(buf, sizeof(buf), "%.*f %s", d.decimals, shown, d.unit);
    return buf;
}

}  // namespace mirroar
