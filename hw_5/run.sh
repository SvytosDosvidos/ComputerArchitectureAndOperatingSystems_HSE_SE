#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")"

if (( $# == 0 )); then
    set -- 10 10 4,3,2,1 4,3,2,1 random 0 unique AB 60 350 42
fi
ip=127.0.0.1
port=${PORT:-25222}
for strategy in "${CENTER:-random}" "${SHIP:-random}"; do
    if [[ $strategy != scan && $strategy != random ]]; then
        echo "Допустимые стратегии: scan и random" >&2
        exit 1
    fi
done
pids=()
roles=()
for program in server participant observer; do
    [[ -x ./build/$program ]] || { echo "Сначала выполните make" >&2; exit 1; }
done

cleanup() {
    if (( ${#pids[@]} )); then
        kill "${pids[@]}" 2>/dev/null || true
        wait || true
    fi
}
trap cleanup EXIT
trap 'exit 130' INT TERM

./build/server "$ip" "$port" "$@" >"${SERVER_LOG:-/dev/null}" &
server=$!
pids+=("$server")
sleep 0.1
if ! kill -0 "$server" 2>/dev/null; then
    wait "$server"
    exit 1
fi

./build/observer "$ip" "$port" &
watcher=$!
pids+=("$watcher")
sleep 0.1

launch_team() {
    local team=$1 i
    local -a lengths
    IFS=, read -ra lengths <<< "$2"
    for ((i = 0; i <= ${#lengths[@]}; ++i)); do
        local strategy=${SHIP:-random}
        if (( i == 0 )); then strategy=${CENTER:-random}; fi
        ./build/participant "$ip" "$port" "$team$i" "$strategy" >/dev/null &
        pids+=("$!")
        roles+=("$team$i")
    done
}

launch_team A "$3"
launch_team B "$4"
status=0
wait "$server" || status=$?
if (( status != 0 && status != 130 && status != 143 )); then exit "$status"; fi
wait "$watcher" || status=$?
for i in "${!roles[@]}"; do
    if wait "${pids[i+2]}"; then
        continue
    else
        echo "Исходный процесс ${roles[i]} завершился с кодом $?" >&2
    fi
done
pids=()
exit "$status"
