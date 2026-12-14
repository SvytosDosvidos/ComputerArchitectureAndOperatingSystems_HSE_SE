#ifndef COMMON_H
#define COMMON_H

#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>

enum { SIDE = 15, AREA = SIDE * SIDE, TEAM = 9, WATCH = 2 * TEAM, WINDOW = 16 };
enum { HELLO = 1, BYE, WAIT, PLAN, FIRE, ANSWER, EVENT, STOP, REJECT, BUSY };

typedef struct {
    struct sockaddr_in remote;
    struct in_addr local;
} Endpoint;

typedef struct {
    uint32_t game, round, seed, seq;
    uint8_t type, id, height, width, repeat, count, hp, n;
    union {
        uint8_t cells[AREA];
        char text[488];
    };
} Packet;

_Static_assert(sizeof(Packet) == 512, "Unexpected UDP packet size");

extern volatile sig_atomic_t stopped;
extern int output_failed;

void print_log(const char *format, ...);
void fail(const char *message);
int number(const char *s, int min, int max);
int open_socket(const char *ip, const char *port, int server);
int64_t now_ms(void);
int receive_packet(int fd, Packet *p, Endpoint *address, int timeout);
void send_packet(int fd, Packet p, const Endpoint *address);
void shuffle(uint8_t *items, int n);
int run_client(const char *ip, const char *port, int id, void (*respond)(Packet *));

#endif
