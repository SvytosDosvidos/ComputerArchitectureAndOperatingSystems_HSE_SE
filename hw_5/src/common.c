#define _DEFAULT_SOURCE
#include "common.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

volatile sig_atomic_t stopped;
int output_failed;

void print_log(const char *format, ...) {
    if (output_failed)
        return;
    va_list args;
    va_start(args, format);
    int written = vdprintf(STDOUT_FILENO, format, args);
    va_end(args);
    if (written < 0) {
        output_failed = 1;
        perror("Ошибка записи журнала");
    }
}

static void stop(int signal_number) {
    stopped = signal_number;
}

void fail(const char *message) {
    dprintf(STDERR_FILENO, "%s\n", message);
    exit(EXIT_FAILURE);
}

int number(const char *s, int min, int max) {
    char *end;
    errno = 0;
    long x = strtol(s, &end, 10);
    if (errno || *s < '0' || *s > '9' || *end || x < min || x > max) {
        dprintf(STDERR_FILENO, "Ожидается число от %d до %d, получено «%s»\n", min, max, s);
        exit(EXIT_FAILURE);
    }
    return (int)x;
}

int open_socket(const char *ip, const char *port, int server) {
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(number(port, 1, 65535))};
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1 || (!server && !addr.sin_addr.s_addr))
        fail("Некорректный IPv4-адрес");
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    int enabled = 1;
    if (fd < 0 || (server && setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &enabled, sizeof(enabled)) < 0) ||
        (server ? bind : connect)(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("UDP");
        exit(EXIT_FAILURE);
    }
    struct sigaction action = {.sa_handler = stop};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    action.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &action, NULL);
    return fd;
}

int64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

typedef union {
    struct cmsghdr align;
    unsigned char bytes[CMSG_SPACE(sizeof(struct in_pktinfo))];
} Control;

void send_packet(int fd, Packet p, const Endpoint *address) {
    p.game = htonl(p.game);
    p.round = htonl(p.round);
    p.seed = htonl(p.seed);
    p.seq = htonl(p.seq);
    struct iovec data = {.iov_base = &p, .iov_len = sizeof(p)};
    struct msghdr msg = {.msg_iov = &data, .msg_iovlen = 1};
    Control control = {0};
    if (address) {
        msg.msg_name = (void *)&address->remote;
        msg.msg_namelen = sizeof(address->remote);
        msg.msg_control = control.bytes;
        msg.msg_controllen = sizeof(control.bytes);
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = IPPROTO_IP;
        c->cmsg_type = IP_PKTINFO;
        c->cmsg_len = CMSG_LEN(sizeof(struct in_pktinfo));
        struct in_pktinfo info = {.ipi_spec_dst = address->local};
        memcpy(CMSG_DATA(c), &info, sizeof(info));
    }
    if (sendmsg(fd, &msg, 0) < 0 && errno != ECONNREFUSED && errno != EINTR)
        perror("sendmsg");
}

int receive_packet(int fd, Packet *p, Endpoint *address, int timeout) {
    struct pollfd poll_fd = {.fd = fd, .events = POLLIN};
    if (poll(&poll_fd, 1, timeout) <= 0)
        return 0;
    struct iovec data = {.iov_base = p, .iov_len = sizeof(*p)};
    struct msghdr msg = {.msg_iov = &data, .msg_iovlen = 1};
    Control control;
    if (address) {
        msg.msg_name = &address->remote;
        msg.msg_namelen = sizeof(address->remote);
        msg.msg_control = control.bytes;
        msg.msg_controllen = sizeof(control.bytes);
    }
    if (recvmsg(fd, &msg, MSG_TRUNC) != sizeof(*p))
        return 0;
    if (address) {
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        if (!c || c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_PKTINFO ||
            c->cmsg_len < CMSG_LEN(sizeof(struct in_pktinfo)))
            return 0;
        struct in_pktinfo info;
        memcpy(&info, CMSG_DATA(c), sizeof(info));
        address->local = info.ipi_addr;
    }
    p->game = ntohl(p->game);
    p->round = ntohl(p->round);
    p->seed = ntohl(p->seed);
    p->seq = ntohl(p->seq);
    return 1;
}

void shuffle(uint8_t *items, int n) {
    for (int i = n - 1; i > 0; --i) {
        int j = rand() % (i + 1);
        uint8_t tmp = items[i];
        items[i] = items[j];
        items[j] = tmp;
    }
}
