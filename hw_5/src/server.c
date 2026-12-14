#include "game.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

enum { CAPACITY = WATCH + 64, TIMEOUT = 1500 };
enum { PAUSE, PLANNING, FIRING };

typedef struct {
    Endpoint address;
    int64_t seen;
    uint32_t next_seq;
} Peer;

static Peer peers[CAPACITY];
static int fd, phase;
static uint32_t game;
static int64_t next_round;
static Packet *history;
static uint32_t first = 1, tail = 1, capacity;
static const char *result;

static void send_to(int slot, Packet p) {
    p.game = game;
    send_packet(fd, p, &peers[slot].address);
}

static void message(int slot, int type, const char *text) {
    Packet p = {.type = type, .seq = tail};
    snprintf(p.text, sizeof(p.text), "%s", text);
    send_to(slot, p);
}

static void reserve_event(void) {
    uint32_t oldest = round_no ? tail : first;
    for (int i = WATCH; i < CAPACITY; ++i)
        if (peers[i].seen && peers[i].next_seq < oldest)
            oldest = peers[i].next_seq;
    if (oldest > first) {
        memmove(history, history + (oldest - first), (tail - oldest) * sizeof(Packet));
        first = oldest;
    }
    if (tail - first >= capacity / 2) {
        capacity = capacity ? 2 * capacity : 512;
        Packet *larger = realloc(history, capacity * sizeof(Packet));
        if (!larger)
            fail("Недостаточно памяти для журнала");
        history = larger;
    }
}

void event(const char *format, ...) {
    if (tail - first == capacity)
        reserve_event();
    Packet p = {.type = EVENT, .seq = tail, .round = round_no};
    va_list args;
    va_start(args, format);
    vsnprintf(p.text, sizeof(p.text), format, args);
    va_end(args);
    print_log("%s\n", p.text);
    history[tail - first] = p;
    ++tail;
}

static void send_events(int slot, uint32_t seq) {
    Peer *peer = &peers[slot];
    if (!seq) {
        send_to(slot, (Packet){.type = WAIT, .seq = peer->next_seq});
        return;
    }
    if (seq < peer->next_seq || seq > tail)
        return;
    if (seq > peer->next_seq) {
        peer->next_seq = seq;
        peer->seen = now_ms();
    }
    if (seq == tail) {
        if (result)
            message(slot, STOP, result);
        else
            send_to(slot, (Packet){.type = WAIT, .seq = tail});
    } else {
        uint32_t end = tail - seq > WINDOW ? seq + WINDOW : tail;
        for (; seq < end; ++seq) {
            Packet p = history[seq - first];
            p.count = seq + 1 == end;
            send_to(slot, p);
        }
    }
}

static int active(int id) {
    return id % TEAM == 0 || players[id].hp > 0;
}

static int pending(int id) {
    int stage = id % TEAM == 0 ? PLANNING : FIRING;
    return phase == stage && active(id) && !players[id].done;
}

static void disconnect_peer(int slot) {
    peers[slot].seen = 0;
    if (result)
        return;
    if (slot >= WATCH)
        event("Наблюдатель %d отключён", slot - WATCH + 1);
    else if (active(slot))
        event("%c%d отключён, ожидание возврата", 'A' + slot / TEAM, slot % TEAM);
}

static int same_address(const Endpoint *a, const Endpoint *b) {
    return a->remote.sin_port == b->remote.sin_port &&
           a->remote.sin_addr.s_addr == b->remote.sin_addr.s_addr &&
           a->local.s_addr == b->local.s_addr;
}

static int observer_slot(const Endpoint *addr) {
    int free_slot = -1;
    for (int i = WATCH; i < CAPACITY; ++i) {
        if (peers[i].seen && same_address(addr, &peers[i].address))
            return i;
        if (!peers[i].seen && free_slot == -1)
            free_slot = i;
    }
    return free_slot;
}

static void reject(const Endpoint *addr, const char *reason) {
    Packet p = {.game = game, .type = REJECT};
    snprintf(p.text, sizeof(p.text), "%s", reason);
    send_packet(fd, p, addr);
}

static void handle(const Packet *p, const Endpoint *addr) {
    if (p->id > WATCH || (p->type != HELLO && p->type != BYE && p->type != ANSWER))
        return;
    if (p->game != game) {
        if (p->type == HELLO) {
            if (p->game)
                reject(addr, "Сервер сменил сеанс");
            else if (result)
                reject(addr, "Партия завершена");
            else
                send_packet(fd, (Packet){.game = game, .type = WAIT}, addr);
        }
        return;
    }
    int slot = p->id == WATCH ? observer_slot(addr) : p->id;
    if (result && p->type == HELLO &&
        (slot < 0 || !peers[slot].seen || !same_address(addr, &peers[slot].address))) {
        reject(addr, "Партия завершена");
        return;
    }
    if (slot < 0 || (slot < WATCH && slot % TEAM > fleets[slot / TEAM].count)) {
        if (p->type == HELLO)
            reject(addr, slot < 0 ? "Нет места для наблюдателя" : "Указан неверный номер корабля");
        return;
    }
    Peer *peer = &peers[slot];
    if (peer->seen && !same_address(addr, &peer->address)) {
        if (p->type == HELLO)
            send_packet(fd, (Packet){.game = game, .type = BUSY}, addr);
        return;
    }
    if (p->type == BYE) {
        if (peer->seen)
            disconnect_peer(slot);
        return;
    }
    if (result) {
        if (p->type == HELLO && peer->seen) {
            if (slot >= WATCH)
                send_events(slot, p->seq);
            else
                message(slot, STOP, result);
        }
        return;
    }
    if (p->type == ANSWER) {
        if (slot < WATCH && peer->seen && pending(slot) && accept_answer(p))
            peer->seen = now_ms();
        return;
    }
    int joined = !peer->seen;
    peer->address = *addr;
    peer->seen = now_ms();
    if (slot < WATCH && !active(slot)) {
        message(slot, STOP, "Корабль уничтожен");
        return;
    }
    if (joined) {
        if (slot >= WATCH) {
            peer->next_seq = round_no ? tail : first;
            if (p->seq && p->seq < peer->next_seq) {
                message(slot, REJECT, "Регистрация истекла. Переподключите наблюдателя");
                peer->seen = 0;
                return;
            }
            event("Наблюдатель %d подключён. Текущий раунд %u", slot - WATCH + 1, round_no);
            if (round_no) {
                describe(0);
                describe(1);
            }
            for (int i = 0; i < WATCH; ++i)
                if (active(i) && !peers[i].seen)
                    event("Ожидается %c%d", 'A' + i / TEAM, i % TEAM);
        } else {
            event("%c%d подключён", 'A' + slot / TEAM, slot % TEAM);
            message(slot, EVENT, "Подключение подтверждено");
        }
    }
    if (slot >= WATCH)
        send_events(slot, p->seq);
    else if (pending(slot))
        send_to(slot, players[slot].task);
    else
        send_to(slot, (Packet){.type = WAIT});
}

static void dispatch(void) {
    for (int i = 0; i < WATCH; ++i) {
        int id = (first_team * TEAM + i) % WATCH;
        if (pending(id))
            send_to(id, players[id].task);
    }
}

static const char *advance(void) {
    int64_t now = now_ms();
    int ready = 1;
    for (int i = 0; i < CAPACITY; ++i) {
        if (peers[i].seen && now - peers[i].seen > TIMEOUT)
            disconnect_peer(i);
        if (i < WATCH && active(i) && (!peers[i].seen || pending(i)))
            ready = 0;
    }
    if (!ready)
        return NULL;
    if (phase == PAUSE) {
        if (now < next_round)
            return NULL;
        start_round();
        phase = PLANNING;
        dispatch();
    } else if (phase == PLANNING) {
        assign_shots(first_team);
        assign_shots(1 - first_team);
        phase = FIRING;
        dispatch();
    } else {
        const char *outcome = resolve_round();
        if (outcome)
            return outcome;
        for (int i = 0; i < WATCH; ++i) {
            if (peers[i].seen && !active(i))
                message(i, STOP, "Корабль уничтожен");
        }
        next_round = now_ms() + delay_ms;
        phase = PAUSE;
    }
    return NULL;
}

static void receive_one(void) {
    Packet p;
    Endpoint addr;
    if (receive_packet(fd, &p, &addr, 25))
        handle(&p, &addr);
}

static void finish(void) {
    print_log("%s\n", result);
    int64_t now = now_ms();
    for (int i = 0; i < CAPACITY; ++i) {
        if (!peers[i].seen)
            continue;
        peers[i].seen = now;
        if (i < WATCH)
            message(i, STOP, result);
    }
    for (;;) {
        int waiting = 0;
        now = now_ms();
        for (int i = 0; i < CAPACITY; ++i) {
            if (now - peers[i].seen >= 3000)
                peers[i].seen = 0;
            if (peers[i].seen)
                waiting = 1;
        }
        if (!waiting)
            break;
        receive_one();
    }
}

int main(int argc, char **argv) {
    configure(argc, argv);
    fd = open_socket(argv[1], argv[2], 1);
    do {
        if (getrandom(&game, sizeof(game), 0) != sizeof(game))
            fail("Не удалось получить идентификатор сеанса");
    } while (!game);
    event("Судья слушает %s:%s. Ожидание центров и кораблей", argv[1], argv[2]);
    describe(0);
    describe(1);
    while (!stopped && !result) {
        receive_one();
        if (!stopped)
            result = advance();
    }
    int status = result ? 0 : 128 + stopped;
    if (!result)
        result = "Сервер остановлен";
    finish();
    free(history);
    close(fd);
    return status ? status : output_failed;
}
