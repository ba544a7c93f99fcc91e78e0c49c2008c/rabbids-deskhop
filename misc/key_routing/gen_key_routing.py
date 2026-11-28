#!/usr/bin/env python3
"""Generate key_routing_config.h from key_routing.conf (see KEY_ROUTING.md).

Usage: gen_key_routing.py <key_routing.conf> <output.h>

Exits non-zero with "<file>:<line>: <message>" on any error, which stops the
CMake configure step (and so the build).
"""

import sys

MODIFIERS = {
    "left_ctrl": 0x01, "left_shift": 0x02, "left_alt": 0x04, "left_gui": 0x08,
    "right_ctrl": 0x10, "right_shift": 0x20, "right_alt": 0x40, "right_gui": 0x80,
    "altgr": 0x40, "left_win": 0x08, "right_win": 0x80,
}

# HID usage IDs, Keyboard/Keypad page (USB HID Usage Tables, section 10).
KEYS = {}
for i, c in enumerate("abcdefghijklmnopqrstuvwxyz"):
    KEYS[c] = 0x04 + i
for i, c in enumerate("1234567890"):
    KEYS[c] = 0x1E + i
KEYS.update({
    "enter": 0x28, "esc": 0x29, "escape": 0x29, "backspace": 0x2A, "tab": 0x2B,
    "space": 0x2C, "minus": 0x2D, "equal": 0x2E, "bracket_left": 0x2F,
    "bracket_right": 0x30, "backslash": 0x31, "non_us_hash": 0x32, "semicolon": 0x33,
    "apostrophe": 0x34, "grave": 0x35, "comma": 0x36, "period": 0x37, "slash": 0x38,
    "caps_lock": 0x39,
    "print_screen": 0x46, "scroll_lock": 0x47, "pause": 0x48, "insert": 0x49,
    "home": 0x4A, "page_up": 0x4B, "delete": 0x4C, "end": 0x4D, "page_down": 0x4E,
    "right": 0x4F, "left": 0x50, "down": 0x51, "up": 0x52,
    "num_lock": 0x53, "kp_divide": 0x54, "kp_multiply": 0x55, "kp_minus": 0x56,
    "kp_plus": 0x57, "kp_enter": 0x58,
    "kp_1": 0x59, "kp_2": 0x5A, "kp_3": 0x5B, "kp_4": 0x5C, "kp_5": 0x5D,
    "kp_6": 0x5E, "kp_7": 0x5F, "kp_8": 0x60, "kp_9": 0x61, "kp_0": 0x62,
    "kp_period": 0x63, "kp_decimal": 0x63, "non_us_backslash": 0x64,
    "menu": 0x65, "application": 0x65, "kp_equal": 0x67, "kp_comma": 0x85,
    "kp_equal_as400": 0x86,
})
for i in range(1, 13):
    KEYS[f"f{i}"] = 0x3A + i - 1
for i in range(13, 25):
    KEYS[f"f{i}"] = 0x68 + i - 13

GROUPS = {
    # The 17 keys of a 105-key keypad (Num Lock .. decimal point), plus the
    # keypad = and , found on some layouts.
    "keypad": list(range(0x53, 0x64)) + [0x67, 0x85, 0x86],
}


class ConfError(Exception):
    def __init__(self, line, message):
        super().__init__(message)
        self.line = line


def parse_key(name, line):
    """One key name, group or 0xNN code -> (set of keycodes, modifier mask)."""
    n = name.lower()
    if n in MODIFIERS:
        return set(), MODIFIERS[n]
    if n in GROUPS:
        return set(GROUPS[n]), 0
    if n in KEYS:
        return {KEYS[n]}, 0
    if n.startswith("0x"):
        try:
            code = int(n, 16)
        except ValueError:
            code = -1
        if 0x04 <= code <= 0xE7 and not 0xE0 <= code <= 0xE7:
            return {code}, 0
        raise ConfError(line, f"'{name}': HID code must be 0x04..0xDF (modifiers by name)")
    raise ConfError(line, f"unknown key '{name}' (see the list at the top of key_routing.conf)")


def parse(text):
    rules = {}
    for lineno, raw in enumerate(text.splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if ":" not in line:
            raise ConfError(lineno, f"expected 'rule: values', got '{line}'")
        key, value = (part.strip() for part in line.split(":", 1))
        key = key.lower()
        if key not in ("enabled", "to_a", "to_b", "toggle"):
            raise ConfError(lineno, f"unknown rule '{key}' (enabled, to_a, to_b, toggle)")
        if key in rules:
            raise ConfError(lineno, f"rule '{key}' given twice (first on line {rules[key][0]})")
        rules[key] = (lineno, value)

    out = {"enabled": True, "keys": {"a": set(), "b": set()}, "mods": {"a": 0, "b": 0},
           "toggle_mod": 0, "toggle_key": 0}

    if "enabled" in rules:
        lineno, value = rules["enabled"]
        if value.lower() not in ("on", "off"):
            raise ConfError(lineno, f"enabled must be 'on' or 'off', got '{value}'")
        out["enabled"] = value.lower() == "on"

    lines = {}
    for side in ("a", "b"):
        lineno, value = rules.get(f"to_{side}", (0, ""))
        lines[side] = lineno
        for name in value.split():
            keys, mods = parse_key(name, lineno)
            out["keys"][side] |= keys
            out["mods"][side] |= mods

    both_keys = out["keys"]["a"] & out["keys"]["b"]
    both_mods = out["mods"]["a"] & out["mods"]["b"]
    if both_keys or both_mods:
        what = [f"0x{k:02X}" for k in sorted(both_keys)]
        what += [n for n, m in MODIFIERS.items() if both_mods & m and "win" not in n and n != "altgr"]
        raise ConfError(lines["b"], f"in both to_a and to_b: {', '.join(what)}")

    if "toggle" in rules:
        lineno, value = rules["toggle"]
        if value.lower() != "none":
            parts = [p for p in value.split("+") if p]
            if not parts or " " in value.strip():
                raise ConfError(lineno, f"toggle must be keys joined by '+', got '{value}'")
            keys = set()
            for name in parts:
                k, m = parse_key(name, lineno)
                if len(k) > 1:
                    raise ConfError(lineno, f"toggle: '{name}' is a group, give one key")
                keys |= k
                out["toggle_mod"] |= m
            if len(keys) != 1:
                raise ConfError(lineno, "toggle needs exactly one non-modifier key (e.g. right_ctrl+num_lock)")
            out["toggle_key"] = keys.pop()

    return out


def bitmap(keys):
    data = [0] * 32
    for k in keys:
        data[k >> 3] |= 1 << (k & 7)
    return "{" + ", ".join(f"0x{b:02X}" for b in data) + "}"


def render(conf, source):
    return f"""/* Generated from {source} by misc/key_routing/gen_key_routing.py. Do not edit. */
#pragma once

#define KEY_ROUTING_ENABLED    {1 if conf["enabled"] else 0}
#define KEY_ROUTING_KEYS_A     {bitmap(conf["keys"]["a"])}
#define KEY_ROUTING_KEYS_B     {bitmap(conf["keys"]["b"])}
#define KEY_ROUTING_MODS_A     0x{conf["mods"]["a"]:02X}
#define KEY_ROUTING_MODS_B     0x{conf["mods"]["b"]:02X}
#define KEY_ROUTING_TOGGLE_MOD 0x{conf["toggle_mod"]:02X}
#define KEY_ROUTING_TOGGLE_KEY 0x{conf["toggle_key"]:02X} /* 0 = no toggle hotkey */
"""


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: gen_key_routing.py <key_routing.conf> <output.h>")
    src, dst = sys.argv[1], sys.argv[2]
    try:
        with open(src, encoding="utf-8") as f:
            conf = parse(f.read())
    except ConfError as e:
        sys.exit(f"{src}:{e.line}: {e}")
    except OSError as e:
        sys.exit(f"{src}: {e.strerror}")

    text = render(conf, src.rsplit("/", 1)[-1])
    # Rewrite only on change, so an untouched config doesn't rebuild everything.
    try:
        with open(dst, encoding="ascii") as f:
            if f.read() == text:
                return
    except OSError:
        pass
    with open(dst, "w", encoding="ascii") as f:
        f.write(text)
    a, b = conf["keys"], conf["mods"]
    print(f"key routing: to_a {len(a['a'])} keys mods 0x{b['a']:02X}, "
          f"to_b {len(a['b'])} keys mods 0x{b['b']:02X}, "
          f"{'on' if conf['enabled'] else 'off'} at boot", file=sys.stderr)


if __name__ == "__main__":
    main()
