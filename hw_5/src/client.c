#include "common.h"

#include <stdio.h>
#include <unistd.h>

static int print_events(Packet pending[], Packet *hello, const Packet *p) {
    if (!hello->seq || p->seq < hello->seq || p->seq - hello->seq >= WINDOW)
        return 0;
    pending[p->seq % WINDOW] = *p;
    int request = 0;
    while (pending[hello->seq % WINDOW].seq == hello->seq) {
        Packet *event = &pending[hello->seq % WINDOW];
        print_log("%.*s\n", (int)sizeof(event->text), event->text);
        if (output_failed)
            break;
        if (event->count)
            request = 1;
        ++hello->seq;
    }
    return request;
}

int run_client(const char *ip, const char *port, int id, void (*respond)(Packet *)) {
    int fd = open_socket(ip, port, 0);
    Packet hello = {.type = HELLO, .id = id};
    Packet pending[WINDOW] = {0};
    int64_t next = 0, last = now_ms(), busy_until = 0;
    uint32_t answered = 0;
    int status = 0, finished = 0;
    while (!stopped) {
        int64_t now = now_ms();
        if (now - last >= 6000) {
            dprintf(STDERR_FILENO, "Сервер не отвечает\n");
            status = 1;
            break;
        }
        if (now >= next) {
            send_packet(fd, hello, NULL);
            next = now + (id == WATCH ? 50 : 250);
        }
        Packet p;
        if (!receive_packet(fd, &p, NULL, (int)(next - now)) || !p.game)
            continue;
        if (hello.game && hello.game != p.game) {
            dprintf(STDERR_FILENO, "Сервер сменил сеанс\n");
            status = 1;
            break;
        }
        if (!hello.game && p.type == WAIT)
            next = 0;
        hello.game = p.game;
        last = now_ms();
        if (p.type == BUSY) {
            if (!busy_until)
                busy_until = last + 2000;
            if (last < busy_until)
                continue;
            dprintf(STDERR_FILENO, "Роль занята: %c%d\n", 'A' + id / TEAM, id % TEAM);
            status = 1;
            break;
        }
        busy_until = 0;
        if (p.type == REJECT) {
            dprintf(STDERR_FILENO, "%.*s\n", (int)sizeof(p.text), p.text);
            status = 1;
            break;
        }
        if (id == WATCH && p.type == WAIT && !hello.seq && p.seq) {
            hello.seq = p.seq;
            next = 0;
        } else if (id == WATCH && p.type == EVENT) {
            if (print_events(pending, &hello, &p))
                next = 0;
            if (output_failed)
                break;
        } else if (p.type == STOP || p.type == EVENT) {
            if (id == WATCH && (!hello.seq || p.seq != hello.seq))
                continue;
            print_log("%.*s\n", (int)sizeof(p.text), p.text);
            if (p.type == STOP) {
                finished = 1;
                break;
            }
        } else if (respond && p.id == id && (p.type == PLAN || p.type == FIRE)) {
            if (!p.n || p.n > AREA || !p.width || p.width > SIDE ||
                !p.count || (p.type == PLAN && p.count != p.n) ||
                (p.type == FIRE && (p.count > SIDE || (!p.repeat && p.count > p.n))) ||
                p.round < answered)
                continue;
            respond(&p);
            if (p.round != answered) {
                print_log("Раунд %u, %c%d, %s", p.round, 'A' + id / TEAM,
                          id % TEAM, p.type == PLAN ? "план согласован" : "залп");
                if (p.type == FIRE) {
                    for (int i = 0; i < p.count; ++i)
                        print_log(" %c%d", 'A' + p.cells[i] % p.width, 1 + p.cells[i] / p.width);
                    print_log(" (палуб %d)", p.hp);
                }
                print_log("\n");
            }
            answered = p.round;
            p.type = ANSWER;
            send_packet(fd, p, NULL);
        }
    }
    hello.type = BYE;
    send_packet(fd, hello, NULL);
    close(fd);
    if (id == WATCH && stopped && !finished) {
        dprintf(STDERR_FILENO, "Наблюдение прервано, журнал неполный\n");
        return 128 + stopped;
    }
    return status ? status : output_failed;
}
