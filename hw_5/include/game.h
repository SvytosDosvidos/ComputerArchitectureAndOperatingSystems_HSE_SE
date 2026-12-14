#ifndef GAME_H
#define GAME_H

#include "common.h"

typedef struct {
    int length, hp, start, step;
    Packet task;
    int done;
} Player;

typedef struct {
    uint8_t ship[AREA], hit[AREA];
    int count, hp;
} Fleet;

extern Player players[WATCH];
extern Fleet fleets[2];
extern int delay_ms, first_team;
extern uint32_t round_no;

void event(const char *format, ...);
void configure(int argc, char **argv);
void describe(int team);
void start_round(void);
void assign_shots(int team);
int accept_answer(const Packet *p);
const char *resolve_round(void);

#endif
