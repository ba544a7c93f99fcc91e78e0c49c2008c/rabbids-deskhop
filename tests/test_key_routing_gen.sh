#!/bin/sh
# Tests of misc/key_routing/gen_key_routing.py: valid files generate the
# expected header, invalid ones fail with "<file>:<line>: <message>".
set -u
GEN="python3 -B ../misc/key_routing/gen_key_routing.py"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
checks=0
failures=0

# expect_ok <name> <conf text> <grep pattern in header>
expect_ok() {
    checks=$((checks + 1))
    printf '%s' "$2" > "$TMP/in.conf"
    if ! $GEN "$TMP/in.conf" "$TMP/out.h" 2>"$TMP/err"; then
        failures=$((failures + 1)); echo "  FAIL $1: rejected: $(cat "$TMP/err")"; return
    fi
    if ! grep -q -- "$3" "$TMP/out.h"; then
        failures=$((failures + 1)); echo "  FAIL $1: '$3' not in header"
    fi
}

# expect_err <name> <conf text> <expected message fragment>
expect_err() {
    checks=$((checks + 1))
    printf '%s' "$2" > "$TMP/in.conf"
    if $GEN "$TMP/in.conf" "$TMP/out.h" 2>"$TMP/err"; then
        failures=$((failures + 1)); echo "  FAIL $1: accepted"; return
    fi
    if ! grep -q -- "$3" "$TMP/err"; then
        failures=$((failures + 1)); echo "  FAIL $1: message was: $(cat "$TMP/err")"
    fi
}

echo "key routing generator"
expect_ok  "repo default"     "$(cat ../key_routing.conf)"              "KEY_ROUTING_TOGGLE_KEY 0x53"
expect_ok  "off at boot"      "enabled: off"                            "KEY_ROUTING_ENABLED    0"
expect_ok  "empty file"       ""                                        "KEY_ROUTING_MODS_A     0x00"
expect_ok  "to_b modifier"    "to_b: right_gui f13"                     "KEY_ROUTING_MODS_B     0x80"
expect_ok  "hex code"         "to_a: 0x68"                              "0x01, 0x00"
expect_ok  "no toggle"        "toggle: none"                            "KEY_ROUTING_TOGGLE_KEY 0x00"
expect_ok  "case, comments"   "TO_A: KP_1 # comment"                    "KEY_ROUTING_KEYS_A"
expect_err "unknown key"      "to_a: keypad foo"                        "in.conf:1: unknown key 'foo'"
expect_err "unknown rule"     "to_c: a"                                 "unknown rule 'to_c'"
expect_err "line number"      "# c
to_a: a

to_b: zz"                                                               "in.conf:4:"
expect_err "in both lists"    "to_a: kp_1
to_b: keypad"                                                           "in both to_a and to_b: 0x59"
expect_err "modifier in both" "to_a: altgr
to_b: right_alt"                                                        "in both to_a and to_b: right_alt"
expect_err "rule twice"       "to_a: a
to_a: b"                                                                "given twice"
expect_err "bad enabled"      "enabled: yes"                            "'on' or 'off'"
expect_err "toggle no key"    "toggle: right_ctrl"                      "exactly one non-modifier key"
expect_err "toggle two keys"  "toggle: a+b"                             "exactly one non-modifier key"
expect_err "toggle group"     "toggle: right_ctrl+keypad"               "is a group"
expect_err "bad hex"          "to_a: 0xE0"                              "HID code must be"
expect_err "missing colon"    "to_a keypad"                             "expected 'rule: values'"

echo
echo "key_routing_gen: $((checks - failures))/$checks checks passed"
[ "$failures" -eq 0 ]
