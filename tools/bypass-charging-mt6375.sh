#!/system/bin/sh
# Foreground only. Requires a verified MT6375 supply exposing the Linux ABI.
set -eu
base=/sys/class/power_supply
node=$base/mt6375_charger
case ${2:-mt6375_charger} in
    mt6375_charger|mt6375-charger|mt6375) node=$base/${2:-mt6375_charger} ;;
    *) echo "Unknown power supply" >&2; exit 2 ;;
esac
mode=$node/charge_behaviour
level=$base/battery/capacity
fail() { echo "$1" >&2; exit 1; }
[ -r "$mode" ] || fail "No supported charge_behaviour interface"
active() {
    value=$(cat "$mode") || return 1
    case "$value" in
        *"[$1]"*|"$1") return 0 ;;
        *) return 1 ;;
    esac
}
restore() {
    printf '%s\n' auto > "$mode" && active auto || fail "Check charging mode manually"
}
safe_power() {
    [ "$(cat "$node/online")" = 1 ] || return 1
    n=$(cat "$level") || return 1
    case "$n" in ''|*[!0-9]*) return 1 ;; esac
    [ "$n" -gt 20 ] && [ "$n" -le 100 ]
}
case ${1:-status} in
    status) cat "$mode" "$level" ;;
    restore) restore ;;
    run)
        active auto || fail "Expected auto mode"
        grep -Eq '(^|[[:space:]])inhibit-charge([[:space:]]|$)' "$mode" || fail "Unsupported charge mode"
        safe_power || fail "External power and capacity above 20% required"
        trap 'restore' EXIT
        trap 'exit 1' HUP INT TERM
        printf '%s\n' inhibit-charge > "$mode"
        active inhibit-charge || fail "Mode verification failed"
        while safe_power && active inhibit-charge; do sleep 2; done
        ;;
    *) fail "Use status, run or restore" ;;
esac
