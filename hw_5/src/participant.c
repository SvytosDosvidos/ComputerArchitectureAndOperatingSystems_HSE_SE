#include "common.h"

#include <stdlib.h>
#include <string.h>

static int random_order;

static void respond(Packet *p) {
    srand(p->seed);
    uint8_t selected[AREA];
    if (random_order && (p->type == PLAN || !p->repeat))
        shuffle(p->cells, p->n);
    for (int i = 0; i < p->count; ++i) {
        int index = i % p->n;
        if (p->type == PLAN && p->repeat && !random_order)
            index = (i + p->round - 1) % p->n;
        if (p->type == FIRE && p->repeat && random_order)
            index = rand() % p->n;
        selected[i] = p->cells[index];
    }
    memcpy(p->cells, selected, p->count);
    p->n = p->count;
}

int main(int argc, char **argv) {
    if (argc != 5 || strlen(argv[3]) != 2 || !strchr("AB", argv[3][0]) ||
        (strcmp(argv[4], "scan") && strcmp(argv[4], "random")))
        fail("Использование: ./build/participant IP PORT A0|A1..A8|B0|B1..B8 scan|random");
    int id = (argv[3][0] - 'A') * TEAM + number(argv[3] + 1, 0, TEAM - 1);
    random_order = !strcmp(argv[4], "random");
    return run_client(argv[1], argv[2], id, respond);
}
