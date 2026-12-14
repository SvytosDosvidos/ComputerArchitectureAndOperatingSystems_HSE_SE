#include "common.h"

#include <stddef.h>

int main(int argc, char **argv) {
    if (argc != 3)
        fail("Использование: ./build/observer IP PORT");
    return run_client(argv[1], argv[2], WATCH, NULL);
}
