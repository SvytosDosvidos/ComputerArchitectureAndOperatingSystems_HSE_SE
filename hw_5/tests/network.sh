#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
unshare -Urn bash -eu <<'TEST'
dir=$(mktemp -d)
cleanup() {
    for pid in $(jobs -pr); do kill "$pid" 2>/dev/null || true; done
    wait || true
    rm -f "$dir"/*.log
    rmdir "$dir"
}
trap cleanup EXIT
await_line() {
    for ((i = 0; i < 150; ++i)); do
        if [[ -f $1 ]] && grep -Fq "$2" "$1"; then return; fi
        sleep 0.03
    done
    cat "$1"
    exit 1
}
unshare -n sh -c 'echo ready; exec sleep 30' > "$dir/ready.log" &
peer=$!
await_line "$dir/ready.log" ready
remote=(nsenter -t "$peer" -n)
ip link add judge0 type veth peer name team0
ip link set team0 netns "$peer"
ip address add 192.0.2.1/29 dev judge0
ip address add 192.0.2.3/29 dev judge0
ip link set judge0 up
"${remote[@]}" ip address add 192.0.2.2/29 dev team0
"${remote[@]}" ip link set team0 up
ip -br -4 address show judge0
"${remote[@]}" ip -br -4 address show team0

./build/server 0.0.0.0 25222 1 5 5 5 rows 1 unique AB 3 400 42 > "$dir/judge.log" &
server=$!
await_line "$dir/judge.log" "Ожидание"
"${remote[@]}" ./build/observer 192.0.2.3 25222 > "$dir/watch.log" &
watcher=$!
await_line "$dir/watch.log" "Наблюдатель 1 подключён"
clients=()
for id in A0 B0 A1 B1; do
    "${remote[@]}" ./build/participant 192.0.2.1 25222 "$id" scan > "$dir/$id.log" &
    clients+=("$!")
done
await_line "$dir/watch.log" "Итог раунда 1"
kill -TERM "${clients[3]}"
wait "${clients[3]}"
await_line "$dir/watch.log" "B1 отключён"
"${remote[@]}" ./build/participant 192.0.2.3 25222 B1 scan > "$dir/rejoin.log" &
clients[3]=$!
for pid in "$server" "$watcher" "${clients[@]}"; do wait "$pid"; done
cmp "$dir/judge.log" "$dir/watch.log"
grep -E '^(B1 (подключён|отключён)|Итог раунда|Ничья)' "$dir/watch.log"
grep -q 'Итог раунда 3, палуб A=2 B=2' "$dir/watch.log"
grep -q 'Ничья' "$dir/rejoin.log"

if [[ ${JITTER:-0} == 1 ]]; then
    ip link set lo up
    fleet=15,15,15,15,15,15,15,15
    tc qdisc add dev lo root netem delay 5ms 1ms
    time SERVER_LOG="$dir/judge.log" timeout 30 bash run.sh \
        15 15 "$fleet" "$fleet" rows 15 unique AB 1 0 10 > "$dir/watch.log"
    cmp "$dir/judge.log" "$dir/watch.log"
    [[ $(grep -c '→ [A-O][0-9]' "$dir/watch.log") == 240 ]]
    echo "OK  Оба журнала совпали при переменной задержке"
fi
TEST
