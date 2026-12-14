#include "game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Player players[WATCH];
Fleet fleets[2];
int delay_ms, first_team;
uint32_t round_no;

static int height, width, area, shots, repeat;
static unsigned limit, seed;

static int option(const char *value, const char *a, const char *b) {
    if (!strcmp(value, a))
        return 0;
    if (!strcmp(value, b))
        return 1;
    dprintf(2, "Ожидается %s или %s, получено «%s»\n", a, b, value);
    exit(EXIT_FAILURE);
}

static void read_fleet(int team, char *list) {
    Fleet *f = &fleets[team];
    while (list) {
        char *next = strchr(list, ',');
        if (next)
            *next++ = '\0';
        if (++f->count >= TEAM)
            fail("Во флоте должно быть от 1 до 8 кораблей");
        Player *s = &players[team * TEAM + f->count];
        s->hp = s->length = number(list, 1, height > width ? height : width);
        f->hp += s->hp;
        list = next;
    }
    if (f->hp > area || (!repeat && f->count * shots > area))
        fail("Поле слишком мало для флота или полного залпа");
}

static int fits(Fleet *f, int length, int pos, int vertical) {
    int room = vertical ? height - pos / width : width - pos % width;
    if (room < length)
        return 0;
    for (int i = 0; i < length; ++i)
        if (f->ship[pos + i * (vertical ? width : 1)])
            return 0;
    return 1;
}

static void mark(Fleet *f, Player *s, int id) {
    for (int i = 0; i < s->length; ++i)
        f->ship[s->start + i * s->step] = id;
}

static int place_ship(Fleet *f, int id, int random_layout) {
    Player *s = &players[id];
    int choices = 0;
    for (int vertical = 0; vertical <= 1; ++vertical) {
        for (int pos = 0; pos < area; ++pos) {
            if (!fits(f, s->length, pos, vertical))
                continue;
            ++choices;
            if (choices == 1 || (random_layout && rand() % choices == 0)) {
                s->start = pos;
                s->step = vertical ? width : 1;
            }
        }
    }
    if (!choices)
        return 0;
    mark(f, s, id);
    return 1;
}

static int enough_space(const Fleet *f, const int *ids) {
    int runs[SIDE + 1] = {0};
    for (int vertical = 0; vertical <= 1; ++vertical) {
        int lines = vertical ? width : height;
        int span = vertical ? height : width;
        for (int i = 0; i < lines; ++i) {
            int free_cells = 0;
            for (int j = 0; j < span; ++j) {
                int pos = vertical ? j * width + i : i * width + j;
                if (!f->ship[pos]) {
                    ++free_cells;
                } else {
                    ++runs[free_cells];
                    free_cells = 0;
                }
            }
            ++runs[free_cells];
        }
    }

    for (int i = 0; ids[i]; ++i) {
        int length = players[ids[i]].length;
        int next = i ? players[ids[i - 1]].length : length;
        int slots = 0;
        for (int span = length; span <= SIDE; ++span)
            slots += runs[span] * (1 + (span - length) / next);
        if (slots < i + 1)
            return 0;
    }
    return 1;
}

static int backtrack(Fleet *f, const int *ids, int first) {
    if (!ids[0])
        return 1;
    if (!enough_space(f, ids))
        return 0;
    Player *s = &players[ids[0]];
    int same_length = s->length == players[ids[1]].length;
    int end = s->length == 1 ? area : 2 * area;
    for (int k = first; k < end; ++k) {
        int pos = k % area, vertical = k >= area;
        if (!fits(f, s->length, pos, vertical))
            continue;
        s->start = pos;
        s->step = vertical ? width : 1;
        mark(f, s, ids[0]);
        if (backtrack(f, ids + 1, same_length ? k + 1 : 0))
            return 1;
        mark(f, s, 0);
    }
    return 0;
}

static void place_fleet(int team, int random_layout) {
    Fleet *f = &fleets[team];
    for (int attempt = 0; attempt < (random_layout ? 200 : 1); ++attempt) {
        memset(f->ship, 0, sizeof(f->ship));
        int i = 1;
        while (i <= f->count && place_ship(f, team * TEAM + i, random_layout))
            ++i;
        if (i > f->count)
            return;
    }
    memset(f->ship, 0, sizeof(f->ship));
    int ids[TEAM] = {0};
    for (int i = 0; i < f->count; ++i) {
        int id = team * TEAM + i + 1;
        int j = i;
        while (j && players[ids[j - 1]].length < players[id].length) {
            ids[j] = ids[j - 1];
            --j;
        }
        ids[j] = id;
    }
    if (!backtrack(f, ids, 0))
        fail("Корабли не помещаются на поле");
}

void configure(int argc, char **argv) {
    if (argc != 14)
        fail("Использование: ./build/server IP PORT H W A B rows|random SHOTS unique|repeat AB|BA ROUNDS DELAY_MS SEED");
    height = number(argv[3], 1, SIDE);
    width = number(argv[4], 1, SIDE);
    area = height * width;
    int random_layout = option(argv[7], "rows", "random");
    shots = number(argv[8], 0, SIDE);
    repeat = option(argv[9], "unique", "repeat");
    first_team = option(argv[10], "AB", "BA");
    limit = number(argv[11], 1, 100000);
    delay_ms = number(argv[12], 0, 60000);
    seed = number(argv[13], 0, 2147483647);
    srand(seed);
    for (int t = 0; t < 2; ++t) {
        read_fleet(t, argv[5 + t]);
        place_fleet(t, random_layout);
    }
}

static void show_field(int team) {
    Fleet *f = &fleets[team];
    char field[(SIDE + 4) * (SIDE + 1) + 1];
    int n = snprintf(field, sizeof(field), "%c  %.*s", 'A' + team, width, "ABCDEFGHIJKLMNO");
    for (int row = 0; row < height; ++row) {
        n += snprintf(field + n, sizeof(field) - n, "\n%2d ", row + 1);
        for (int col = 0; col < width; ++col) {
            int pos = row * width + col;
            int id = f->ship[pos];
            if (f->hit[pos])
                field[n++] = id ? 'X' : '.';
            else
                field[n++] = id ? '0' + id % TEAM : '~';
        }
    }
    field[n] = '\0';
    event("%s", field);
}

void describe(int team) {
    Fleet *f = &fleets[team];
    event("Флот %c, поле %dx%d, палуб %d", 'A' + team, height, width, f->hp);
    for (int i = 1; i <= f->count; ++i) {
        Player *s = &players[team * TEAM + i];
        int end = s->start + (s->length - 1) * s->step;
        event("%c%d на %c%d–%c%d, целых палуб %d/%d", 'A' + team, i,
              'A' + s->start % width, 1 + s->start / width,
              'A' + end % width, 1 + end / width, s->hp, s->length);
    }
    show_field(team);
}

static void prepare(int id, int type) {
    Player *s = &players[id];
    s->done = 0;
    s->task = (Packet){.type = type, .id = id, .round = round_no, .hp = s->hp,
                       .height = height, .width = width, .repeat = repeat,
                       .seed = seed + 1000003u * round_no + 7919u * id};
}

void start_round(void) {
    event("Раунд %u из %u", ++round_no, limit);
    for (int turn = 0; turn < 2; ++turn) {
        int team = first_team ^ turn;
        int base = team * TEAM;
        prepare(base, PLAN);
        Packet *plan = &players[base].task;
        for (int i = 0; i < area; ++i)
            if (repeat || !fleets[1 - team].hit[i])
                plan->cells[plan->n++] = i;
        plan->count = plan->n;
        for (int i = 1; i <= fleets[team].count; ++i) {
            Player *s = &players[base + i];
            if (s->hp) {
                prepare(base + i, FIRE);
                s->task.count = shots ? shots : s->hp;
                event("%c%d готов, палуб %d, выстрелов %d", 'A' + team, i, s->hp, s->task.count);
            }
        }
    }
}

void assign_shots(int team) {
    int base = team * TEAM;
    Packet *plan = &players[base].task;
    int need = 0, alive = 0;
    for (int i = 1; i <= fleets[team].count; ++i) {
        Player *s = &players[base + i];
        if (s->hp) {
            need += s->task.count;
            ++alive;
        }
    }
    for (int i = 0; !repeat && plan->n < need && i < area; ++i)
        if (fleets[1 - team].hit[i])
            plan->cells[plan->n++] = i;

    int offset = 0, spare = repeat ? 0 : plan->n - need;
    for (int i = 1; i <= fleets[team].count; ++i) {
        Player *s = &players[base + i];
        if (!s->hp)
            continue;
        Packet *task = &s->task;
        int extra = spare / alive;
        task->n = repeat ? plan->n : task->count + extra;
        memcpy(task->cells, plan->cells + offset, task->n);
        if (!repeat)
            offset += task->n;
        spare -= extra;
        --alive;
    }
    event("Центр %c согласовал цели для %d выстрелов", 'A' + team, need);
}

int accept_answer(const Packet *p) {
    Player *s = &players[p->id];
    Packet *task = &s->task;
    if (s->done || p->round != round_no || p->count != task->count)
        return 0;
    uint8_t allowed[AREA] = {0};
    for (int i = 0; i < task->n; ++i)
        allowed[task->cells[i]] = 1;
    for (int i = 0; i < p->count; ++i) {
        int pos = p->cells[i];
        if (pos >= area || !allowed[pos])
            return 0;
        if (!repeat || task->type == PLAN)
            allowed[pos] = 0;
    }
    memcpy(task->cells, p->cells, task->count);
    s->done = 1;
    return 1;
}

static void apply(int team, int i) {
    Packet *task = &players[team * TEAM + i].task;
    Fleet *enemy = &fleets[1 - team];
    for (int j = 0; j < task->count; ++j) {
        int pos = task->cells[j];
        int id = enemy->ship[pos];
        char x = 'A' + pos % width;
        int y = 1 + pos / width;
        if (enemy->hit[pos] || !id) {
            event("%c%d → %c%d, %s", 'A' + team, i, x, y, enemy->hit[pos] ? "повтор" : "мимо");
        } else {
            Player *target = &players[id];
            --enemy->hp;
            --target->hp;
            event("%c%d → %c%d, попадание в %c%d, палуб %d → %d%s",
                  'A' + team, i, x, y, 'A' + 1 - team, id % TEAM, target->hp + 1,
                  target->hp, target->hp ? "" : ", уничтожен");
        }
        enemy->hit[pos] = 1;
    }
    task->count = 0;
}

const char *resolve_round(void) {
    for (int turn = 0; turn < 2; ++turn) {
        int team = first_team ^ turn;
        for (int i = 1; i <= fleets[team].count; ++i) {
            Packet *task = &players[team * TEAM + i].task;
            if (!task->count)
                continue;
            char cells[SIDE * 5 + 1] = "";
            for (int j = 0; j < task->count; ++j) {
                int pos = task->cells[j];
                snprintf(cells + strlen(cells), sizeof(cells) - strlen(cells),
                         " %c%d", 'A' + pos % width, 1 + pos / width);
            }
            event("Цели %c%d%s", 'A' + team, i, cells);
        }
    }
    event("Все залпы приняты. Применение повреждений");
    for (int turn = 0; turn < 2; ++turn) {
        int team = first_team ^ turn;
        for (int i = 1; i <= fleets[team].count; ++i)
            apply(team, i);
    }
    int a = fleets[0].hp, b = fleets[1].hp;
    show_field(0);
    show_field(1);
    event("Итог раунда %u, палуб A=%d B=%d", round_no, a, b);
    if (!a && !b)
        return "Ничья, оба флота уничтожены";
    if (!a || !b)
        return a ? "Победа A" : "Победа B";
    if (round_no == limit)
        return "Ничья, достигнут предел раундов";
    return NULL;
}
