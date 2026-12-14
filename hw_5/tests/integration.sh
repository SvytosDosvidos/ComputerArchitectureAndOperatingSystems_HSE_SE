#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
export PORT=${PORT:-$((30000 + $$ % 20000))}
export CENTER=scan SHIP=scan
ip=127.0.0.1

cleanup() {
    local pid
    for pid in $(jobs -ps); do kill -CONT "$pid" 2>/dev/null || true; done
    for pid in $(jobs -pr); do kill "$pid" 2>/dev/null || true; done
    wait || true
    rm -f "$tmp"/*.log
    rmdir "$tmp"
}
trap cleanup EXIT
trap 'exit 130' INT TERM

check() {
    if ! grep -Fq "$2" "$1"; then
        cat "$1"
        echo "Не найдено «$2»" >&2
        exit 1
    fi
}

await_line() {
    for ((i = 0; i < 150; ++i)); do
        if [[ -f $1 ]] && grep -Fq "$2" "$1"; then return; fi
        sleep 0.03
    done
    check "$1" "$2"
}

play() {
    timeout 12 bash run.sh "$@" > "$tmp/play.log"
}

expect_status() {
    local expected=$1 actual=0
    shift
    "$@" || actual=$?
    if (( actual != expected )); then
        echo "Ожидался код $expected, получен $actual при выполнении $*" >&2
        exit 1
    fi
}

round_log() {
    awk '/^Раунд / {round_id=$2}
         /^(Цели |Итог |Ничья|Победа)/ {print round_id, $0}' "$1" | LC_ALL=C sort
}

log=$tmp/play.log
play 1 1 1 1 rows 0 unique AB 1 0 42
check "$log" "Ничья, оба флота уничтожены"
[[ $(grep -c 'уничтожен$' "$log") == 2 ]]
echo "OK  Взаимное уничтожение"

play 1 1 1 1 rows 3 repeat BA 1 0 0
[[ $(grep -c 'повтор$' "$log") == 4 ]]
[[ $(grep -c 'попадание' "$log") == 2 ]]
check "$log" "Цели B1 A1 A1 A1"
echo "OK  Повторы и обратный порядок"

play 1 3 3 2 rows 1 unique AB 1 0 7
check "$log" "Итог раунда 1, палуб A=2 B=1"
check "$log" "Ничья, достигнут предел раундов"
play 1 3 3 2 rows 0 unique AB 5 0 7
check "$log" "Победа A"
play 1 3 1 3 rows 0 unique BA 5 0 7
check "$log" "Победа B"
echo "OK  Лимит раундов и победа каждой стороны"

play 1 4 1,2 1,2 rows 1 unique AB 5 0 15
check "$log" "Итог раунда 1, палуб A=1 B=1"
[[ $(grep -c '^Цели A1 ' "$log") == 1 ]]
check "$log" "Цели A2 B1"
echo "OK  Уничтоженный корабль не ходит"

export CENTER=random SHIP=random
play 10 10 4,3,2,1 4,3,2,1 random 0 unique AB 60 0 42
round_log "$log" > "$tmp/first.log"
play 10 10 4,3,2,1 4,3,2,1 random 0 unique BA 60 0 42
round_log "$log" > "$tmp/second.log"
diff "$tmp/first.log" "$tmp/second.log"
check "$log" "готов, палуб 1, выстрелов 1"
echo "OK  Воспроизводимость при смене порядка"

fleet=15,15,15,15,15,15,15,15
SERVER_LOG="$tmp/ref.log" play 15 15 "$fleet" "$fleet" rows 15 unique AB 1 0 10
cmp "$tmp/ref.log" "$log"
awk '
    /^Цели / { if (NF != 17 || ++targets[$2] != 1) exit 1 }
    $2 == "→" { ++shots[$1]; ++total }
    /попадание в/ { ++hits[substr($6,1,1)] }
    /^Итог раунда/ { ++summaries }
    END {
        for (t = 1; t <= 2; ++t) {
            side = t == 1 ? "A" : "B"
            for (i = 1; i <= 8; ++i)
                if (targets[side i] != 1 || shots[side i] != 15) exit 1
        }
        if (total != 240 || summaries != 1 || hits["A"] != 65 || hits["B"] != 57) exit 1
    }
' "$log"
check "$log" "Итог раунда 1, палуб A=55 B=63"
check "$log" "Ничья, достигнут предел раундов"
echo "OK  16 залпов, 240 выстрелов, 122 попадания, журналы совпадают"

scenario=(unique AB 1)
strategy=random
if [[ ${STRESS:-0} == 1 ]]; then
    scenario=(repeat AB 45)
    strategy=scan
fi
./build/server "$ip" "$PORT" 15 15 "$fleet" "$fleet" rows 15 "${scenario[@]}" 0 10 > "$tmp/judge.log" &
judge=$!
await_line "$tmp/judge.log" "Ожидание"
./build/observer "$ip" "$PORT" > "$tmp/slow.log" &
slow=$!
await_line "$tmp/slow.log" "Наблюдатель 1 подключён"
./build/observer "$ip" "$PORT" > "$tmp/fast.log" &
fast=$!
await_line "$tmp/fast.log" "Наблюдатель 2 подключён"
clients=()
if [[ ${STRESS:-0} == 1 ]]; then
    for i in {3..64}; do
        ./build/observer "$ip" "$PORT" > "$tmp/watch$i.log" &
        clients+=("$!")
    done
    await_line "$tmp/judge.log" "Наблюдатель 64 подключён"
    if timeout 2 ./build/observer "$ip" "$PORT" 2> "$tmp/full.log"; then exit 1; else [[ $? == 1 ]]; fi
    check "$tmp/full.log" "Нет места для наблюдателя"
fi
for id in A{0..8} B{0..7}; do
    ./build/participant "$ip" "$PORT" "$id" "$strategy" > /dev/null &
    clients+=("$!")
done
for id in A{0..8} B{0..7}; do await_line "$tmp/judge.log" "$id подключён"; done
kill -STOP "$slow"
./build/participant "$ip" "$PORT" B8 "$strategy" > /dev/null &
clients+=("$!")
sleep 0.12
kill -CONT "$slow"
for pid in "$judge" "$fast" "$slow" "${clients[@]}"; do wait "$pid"; done
cmp "$tmp/judge.log" "$tmp/slow.log"
cmp "$tmp/judge.log" "$tmp/fast.log"
if [[ ${STRESS:-0} == 1 ]]; then
    [[ $(grep -c '^Итог раунда' "$tmp/judge.log") == 45 ]]
    [[ $(grep -c '→ [A-O][0-9]' "$tmp/judge.log") == 8190 ]]
    for i in {3..64}; do cmp "$tmp/judge.log" "$tmp/watch$i.log"; done
    echo "OK  64 полных журнала по 45 раундов и отказ 65-му наблюдателю"
fi
echo "OK  Пауза наблюдателя и получение результата после возобновления"

check_long_game() {
    cmp "$tmp/long.log" "$log"
    [[ $(grep -c '^Итог раунда' "$log") == 45 ]]
    [[ $(grep -c '→ [A-O][0-9]' "$log") == 8190 ]]
    [[ $(grep -c 'попадание в' "$log") == 118 ]]
    check "$log" "Итог раунда 45, палуб A=61 B=61"
    [[ $(tail -1 "$log") == "Ничья, достигнут предел раундов" ]]
}

for delay in 0 1; do
    CENTER=scan SHIP=scan SERVER_LOG="$tmp/long.log" play 15 15 "$fleet" "$fleet" rows 15 repeat AB 45 "$delay" 10
    check_long_game
done
echo "OK  Полный журнал 45 раундов при задержках 0 и 1 мс"

: > "$log"
CENTER=scan SHIP=scan SERVER_LOG="$tmp/long.log" timeout 15 bash run.sh \
    15 15 "$fleet" "$fleet" rows 15 repeat AB 45 10 10 > "$log" &
long_game=$!
await_line "$log" "Итог раунда 1,"
./build/observer "$ip" "$PORT" > "$tmp/guest.log" 2> "$tmp/guest-error.log" &
guest=$!
await_line "$tmp/guest.log" "Флот B"
kill -TERM "$guest"
expect_status 143 wait "$guest"
wait "$long_game"
check "$log" "Наблюдатель 2 отключён"
check_long_game
echo "OK  Отключение второго наблюдателя в длинной партии"

play 2 4 1,2,2,3 1 rows 0 unique AB 2 0 42
check "$log" " 1 4441"
check "$log" " 2 2233"
echo "OK  Перебор расстановок без перенумерации"

play 11 15 7,5,3 9,9,10,11,13 rows 0 unique BA 1 0 30
check "$log" "B5 на A5–M5, целых палуб 13/13"
play 5 1 3,2 5 rows 1 unique AB 1 0 1
check "$log" "A2 на A4–A5, целых палуб 2/2"
echo "OK  Длинные корабли на прямоугольном и узком полях"

reject() {
    if timeout 2 "$@" > /dev/null 2>&1; then
        echo "Приняты неверные параметры $*" >&2
        exit 1
    else
        [[ $? == 1 ]]
    fi
}

reject ./build/server "$ip" "$PORT" 0 1 1 1 rows 0 unique AB 1 0 0
reject ./build/server "$ip" "$PORT" 1 2 2,1 1 rows 0 unique AB 1 0 0
reject ./build/server "$ip" "$PORT" 2 2 1,,1 1 rows 0 unique AB 1 0 0
reject ./build/server "$ip" "$PORT" 2 2 1,1 1 rows 3 unique AB 1 0 0
reject ./build/participant "$ip" "$PORT" A9 random
reject ./build/observer localhost "$PORT"
reject ./build/observer "$ip" 65536
echo "OK  Некорректный ввод"
reject ./build/server "$ip" "$PORT" 7 15 8,8,9,9,10,10,11,11 1 rows 0 unique AB 1 0 42
reject ./build/server "$ip" "$PORT" 15 7 1 8,8,9,9,10,10,11,11 rows 0 unique AB 1 0 42
for shape in "7 15" "15 7"; do
    read -r h w <<< "$shape"
    reject ./build/server "$ip" "$PORT" "$h" "$w" 15,9,9,10,10,11,12,7 1 rows 0 unique AB 1 0 42
    play "$h" "$w" 15,9,9,10,10,11,12,6 1 rows 0 unique AB 1 0 42
    check "$log" "Итог раунда 1"
done
echo "OK  Невозможные расстановки 7×15 и 15×7"

server_log=$tmp/server.log
./build/server 0.0.0.0 "$PORT" 1 5 5 5 rows 1 unique AB 5 600 42 > "$server_log" &
server=$!
await_line "$server_log" "Ожидание"
if timeout 2 ./build/participant "$ip" "$PORT" A2 scan > "$tmp/refused.log" 2> "$tmp/reason.log"; then
    exit 1
else
    [[ $? == 1 ]]
fi
[[ ! -s "$tmp/refused.log" ]]
check "$tmp/reason.log" "неверный номер корабля"
echo "OK  Отказ в регистрации отсутствующего корабля"
printf 'bad' > "/dev/udp/$ip/$PORT"
./build/observer "$ip" "$PORT" > "$tmp/one.log" 2> "$tmp/one-error.log" &
one=$!
await_line "$tmp/one.log" "Флот B"
./build/observer 127.0.0.2 "$PORT" > "$tmp/two.log" &
two=$!
await_line "$tmp/two.log" "Флот B"
./build/participant 127.0.0.2 "$PORT" A1 scan > "$tmp/A1.log" &
pidA1=$!
await_line "$tmp/A1.log" "Подключение подтверждено"
if timeout 4 ./build/participant "$ip" "$PORT" A1 random 2> "$tmp/busy.log"; then
    exit 1
else
    [[ $? == 1 ]]
fi
check "$tmp/busy.log" "Роль занята"
echo "OK  Второй IP и отказ при занятой роли"
for id in A0 B0 B1; do
    ./build/participant "$ip" "$PORT" "$id" scan > "$tmp/$id.log" &
    declare "pid$id=$!"
done
await_line "$tmp/one.log" "Итог раунда 1"
kill -TERM "$one" "$pidA0"
expect_status 143 wait "$one"
wait "$pidA0"
kill -KILL "$pidB1"
wait "$pidB1" 2>/dev/null || true
await_line "$server_log" "A0 отключён"
await_line "$server_log" "B1 отключён"
[[ $(grep -c '^Раунд ' "$server_log") == 1 ]]
./build/observer "$ip" "$PORT" > "$tmp/three.log" &
three=$!
await_line "$tmp/three.log" "целых палуб 4/5"
./build/participant "$ip" "$PORT" A0 random > "$tmp/newA.log" &
new_a=$!
./build/participant "$ip" "$PORT" B1 scan > "$tmp/newB.log" &
new_b=$!
await_line "$tmp/three.log" "Итог раунда 2"
check "$tmp/two.log" "Итог раунда 1"
await_line "$tmp/two.log" "Итог раунда 2"
echo "OK  Два наблюдателя, возврат центра, корабля и наблюдателя"
kill -TERM "$server"
if wait "$server"; then exit 1; else [[ $? == 143 ]]; fi
for pid in "$two" "$three" "$pidB0" "$pidA1" "$new_a" "$new_b"; do wait "$pid"; done
for file in two three B0 A1 newA newB; do check "$tmp/$file.log" "Сервер остановлен"; done
echo "OK  Все подключённые клиенты завершились с сервером"

CENTER=scan SHIP=scan bash run.sh 1 5 5 5 rows 1 unique AB 3 400 42 > "$tmp/run.log" 2> "$tmp/runerr.log" &
wrapper=$!
await_line "$tmp/run.log" "Итог раунда 1"
original=$(pgrep -P "$wrapper" -f 'B1 scan$')
kill -KILL "$original"
./build/participant "$ip" "$PORT" B1 scan > "$tmp/restore.log" &
replacement=$!
await_line "$tmp/run.log" "B1 отключён"
wait "$wrapper"
wait "$replacement"
check "$tmp/run.log" "Итог раунда 3"
check "$tmp/runerr.log" "B1 завершился с кодом 137"
echo "OK  run.sh возвращает 0 после замены B1"

./build/server "$ip" "$PORT" 1 1 1 1 rows 1 unique AB 1 0 42 > "$tmp/crash.log" &
server=$!
await_line "$tmp/crash.log" "Ожидание"
./build/observer "$ip" "$PORT" > "$tmp/watch.log" 2>&1 &
observer=$!
./build/participant "$ip" "$PORT" A1 scan > "$tmp/ship.log" 2>&1 &
ship=$!
await_line "$tmp/watch.log" "Флот B"
await_line "$tmp/ship.log" "Подключение подтверждено"
kill -KILL "$server"
wait "$server" 2>/dev/null || true
for pid in "$observer" "$ship"; do
    if wait "$pid"; then exit 1; else [[ $? == 1 ]]; fi
done
check "$tmp/watch.log" "Сервер не отвечает"
check "$tmp/ship.log" "Сервер не отвечает"
echo "OK  Тайм-аут после аварийного завершения сервера"

./build/server "$ip" "$PORT" 1 5 5 5 rows 1 unique AB 3 5000 42 > "$tmp/old.log" &
server=$!
await_line "$tmp/old.log" "Ожидание"
clients=()
for id in A0 B0 A1 B1; do
    ./build/participant "$ip" "$PORT" "$id" scan > "$tmp/old$id.log" 2>&1 &
    clients+=("$!")
done
await_line "$tmp/old.log" "Итог раунда 1"
kill -KILL "$server"
wait "$server" 2>/dev/null || true
./build/server "$ip" "$PORT" 1 5 5 5 rows 1 unique AB 1 0 45 > "$tmp/new.log" &
server=$!
await_line "$tmp/new.log" "Ожидание"
for pid in "${clients[@]}"; do expect_status 1 wait "$pid"; done
for id in A0 B0 A1 B1; do check "$tmp/old$id.log" "Сервер сменил сеанс"; done
if grep -Eq 'подключён|^Раунд ' "$tmp/new.log"; then exit 1; fi
echo "OK  Старые клиенты не начинают бой после перезапуска"

./build/observer "$ip" "$PORT" > "$tmp/early.log" &
early=$!
await_line "$tmp/early.log" "Наблюдатель 1 подключён"
kill -STOP "$early"
clients=()
for id in A0 B0 A1 B1; do
    ./build/participant "$ip" "$PORT" "$id" scan > /dev/null &
    clients+=("$!")
done
await_line "$tmp/new.log" "Ничья"
expect_status 1 timeout 2 ./build/observer "$ip" "$PORT" 2> "$tmp/late.log"
check "$tmp/late.log" "Партия завершена"
kill -CONT "$early"
for pid in "$early" "$server" "${clients[@]}"; do wait "$pid"; done
cmp "$tmp/new.log" "$tmp/early.log"
echo "OK  Поздний клиент получил отказ, первый дочитал журнал"

expect_status 1 timeout 8 bash run.sh 1 1 1 1 rows 15 repeat BA 100000 60000 2147483647 \
    > /dev/full 2> "$tmp/write.log"
check "$tmp/write.log" "Ошибка записи журнала"
SERVER_LOG=/dev/full expect_status 1 timeout 8 bash run.sh 1 1 1 1 rows 0 unique AB 1 0 42 \
    > "$log" 2> "$tmp/server-write.log"
check "$tmp/server-write.log" "Ошибка записи журнала"
check "$log" "Ничья"
echo "OK  Отказ записи в каждый из двух журналов"

CENTER=scan SHIP=scan SERVER_LOG="$tmp/complete.log" bash run.sh 1 5 5 5 rows 1 unique AB 3 400 42 \
    > "$tmp/interrupted.log" 2> "$tmp/interrupt-error.log" &
wrapper=$!
await_line "$tmp/interrupted.log" "Итог раунда 1"
watcher=$(pgrep -P "$wrapper" -x observer)
kill -INT "$watcher"
expect_status 130 wait "$wrapper"
check "$tmp/interrupt-error.log" "журнал неполный"
[[ $(grep -c '^Итог раунда' "$tmp/interrupted.log") == 1 ]]
[[ $(grep -c '^Итог раунда' "$tmp/complete.log") == 3 ]]
echo "OK  Прерывание наблюдения не прерывает партию"

awk '/^Цели A1 A1$/ {print "Цели A1 B1"; next}
     /^Цели A1 B1$/ {print "Цели A1 A1"; next}
     {print}' "$tmp/complete.log" > "$tmp/swapped.log"
round_log "$tmp/complete.log" > "$tmp/first.log"
round_log "$tmp/swapped.log" > "$tmp/second.log"
if cmp -s "$tmp/first.log" "$tmp/second.log"; then exit 1; fi
echo "OK  Сравнение AB и BA замечает обмен целями между раундами"
