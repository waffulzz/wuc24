#!/usr/bin/env bash
set -euo pipefail

: "${STROOPWAFEL_ROOT:?Set STROOPWAFEL_ROOT to the Stroopwafel source checkout}"
export STROOPWAFEL_ROOT
export PATH="${DEVKITARM:-${DEVKITPRO:-/opt/devkitpro}/devkitARM}/bin:$PATH"
STROOPWAFEL_ROOT=$(cd -- "$STROOPWAFEL_ROOT" && pwd)
plugin_dir=$(cd -- "$(dirname -- "$0")" && pwd)
build_dir=$(mktemp -d)
trap 'rm -r -- "$build_dir"' EXIT

cp -R "$STROOPWAFEL_ROOT/wafel_plugin_example/." "$build_dir/"
cp -R "$plugin_dir/source/." "$plugin_dir/shared/." "$build_dir/source/"
if [[ -n ${WUC24_HOLD_SECONDS:-} ]]; then
    if [[ ! $WUC24_HOLD_SECONDS =~ ^[1-9][0-9]{1,3}$ ]] ||
       (( WUC24_HOLD_SECONDS < 90 || WUC24_HOLD_SECONDS > 1800 )); then
        printf '%s\n' 'WUC24_HOLD_SECONDS must be between 90 and 1800' >&2
        exit 1
    fi
    printf '#define WUC24_HOLD_SECONDS %su\n' "$WUC24_HOLD_SECONDS" |
        cat - "$build_dir/source/main.c" > "$build_dir/source/main.c.configured"
    mv "$build_dir/source/main.c.configured" "$build_dir/source/main.c"
fi
if [[ ${WUC24_PROBE_EMD_OPEN:-0} == 1 ]]; then
    if [[ ${WUC24_PROBE_ECO_WINDOW:-0} != 1 || -n ${WUC24_HOLD_SECONDS:-} ]]; then
        printf '%s\n' 'WUC24_PROBE_EMD_OPEN needs WUC24_PROBE_ECO_WINDOW=1 and no hold' >&2
        exit 1
    fi
    printf '#define WUC24_PROBE_EMD_OPEN 1\n' |
        cat - "$build_dir/source/main.c" > "$build_dir/source/main.c.configured"
    mv "$build_dir/source/main.c.configured" "$build_dir/source/main.c"
fi
if [[ ${WUC24_PROBE_VWII:-0} == 1 ]]; then
    printf '#define WUC24_PROBE_VWII 1\n' |
        cat - "$build_dir/source/main.c" > "$build_dir/source/main.c.configured"
    mv "$build_dir/source/main.c.configured" "$build_dir/source/main.c"
fi
if [[ ${WUC24_PROBE_ECO_SETTINGS:-0} == 1 ]]; then
    printf '#define WUC24_PROBE_ECO_SETTINGS 1\n' |
        cat - "$build_dir/source/main.c" > "$build_dir/source/main.c.configured"
    mv "$build_dir/source/main.c.configured" "$build_dir/source/main.c"
fi
if [[ ${WUC24_PROBE_ECO_WINDOW:-0} == 1 ]]; then
    printf '#define WUC24_PROBE_ECO_WINDOW 1\n' |
        cat - "$build_dir/source/main.c" > "$build_dir/source/main.c.configured"
    mv "$build_dir/source/main.c.configured" "$build_dir/source/main.c"
elif [[ ${WUC24_DOWNLOAD:-0} == 1 ]]; then
    printf '%s\n' '#define WUC24_CONNECT_IPV4 0' '#define WUC24_QUEUE_HOST ""' \
        '#define WUC24_QUEUE_ALL 1' > "$build_dir/source/queue_hosts.h"
    {
        printf '#include "queue_hosts.h"\n'
        cat "$build_dir/source/main.c"
    } > "$build_dir/source/main.c.configured"
    mv "$build_dir/source/main.c.configured" "$build_dir/source/main.c"
elif [[ -n ${WUC24_CONNECT_IPV4:-} ]]; then
    if [[ ! $WUC24_CONNECT_IPV4 =~ ^[[:xdigit:]]{8}$ ]]; then
        printf '%s\n' 'WUC24_CONNECT_IPV4 must be eight hexadecimal IPv4 digits' >&2
        exit 1
    fi
    {
        printf '#define WUC24_CONNECT_IPV4 0x%sU\n' "$WUC24_CONNECT_IPV4"
        if [[ ${WUC24_CONNECT_FORECAST:-0} == 1 ]]; then
            printf '#define WUC24_CONNECT_FORECAST 1\n'
        elif [[ ${WUC24_CONNECT_NEWS:-0} == 1 ]]; then
            printf '#define WUC24_CONNECT_NEWS 1\n'
        elif [[ -n ${WUC24_QUEUE_HOST:-} ]]; then
            if [[ ! $WUC24_QUEUE_HOST =~ ^[a-z0-9][a-z0-9.-]{0,252}$ ]]; then
                printf '%s\n' 'WUC24_QUEUE_HOST must be a lowercase DNS hostname' >&2
                exit 1
            fi
            printf '#define WUC24_QUEUE_HOST "%s"\n' "$WUC24_QUEUE_HOST"
        fi
        cat "$build_dir/source/main.c"
    } > "$build_dir/source/main.c.configured"
    mv "$build_dir/source/main.c.configured" "$build_dir/source/main.c"
fi
make -C "$build_dir"
cp "$build_dir/wafel_plugin_example.ipx" "$plugin_dir/90wuc24_standby.ipx"
