/*
 * memhog — QSentinel simulator helper S2
 * Allocates and touches memory in steps up to ~100 MB, holds for 20 seconds
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef VERSION
#define VERSION "dev"
#endif

#define MAX_MEM_MB 100
#define STEP_MB 10
#define HOLD_SECONDS 20

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s [options]\n", prog);
    fprintf(stderr, "  --max-mb N      Maximum memory in MB (default: %d)\n", MAX_MEM_MB);
    fprintf(stderr, "  --step-mb N     Allocation step in MB (default: %d)\n", STEP_MB);
    fprintf(stderr, "  --hold-sec N    Hold time in seconds (default: %d)\n", HOLD_SECONDS);
    fprintf(stderr, "  --version       Print version and exit\n");
    fprintf(stderr, "\nAllocates memory in steps, touches each page, holds, then releases.\n");
    fprintf(stderr, "Triggers P2_MEM_GROWTH.\n");
}

int main(int argc, char *argv[]) {
    int max_mb = MAX_MEM_MB;
    int step_mb = STEP_MB;
    int hold_sec = HOLD_SECONDS;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--max-mb") == 0 && i + 1 < argc) {
            max_mb = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--step-mb") == 0 && i + 1 < argc) {
            step_mb = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--hold-sec") == 0 && i + 1 < argc) {
            hold_sec = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--version") == 0) {
            printf("QSentinel memhog version %s\n", VERSION);
            return 0;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    printf("QSentinel memhog v%s\n", VERSION);
    printf("Allocating up to %d MB in %d MB steps, holding %d seconds\n", max_mb, step_mb, hold_sec);

    char **blocks = calloc(max_mb / step_mb + 1, sizeof(char *));
    if (!blocks) {
        perror("calloc");
        return 1;
    }

    int num_blocks = 0;
    for (int mb = step_mb; mb <= max_mb; mb += step_mb) {
        size_t bytes = (size_t)mb * 1024 * 1024;
        char *ptr = malloc(bytes);
        if (!ptr) {
            fprintf(stderr, "Failed to allocate %d MB at step %d\n", mb, num_blocks);
            break;
        }

        // Touch every page to ensure physical allocation
        for (size_t i = 0; i < bytes; i += 4096) {
            ptr[i] = (char)(i & 0xFF);
        }

        blocks[num_blocks++] = ptr;
        printf("Allocated %d MB (total blocks: %d)\n", mb, num_blocks);
        sleep(1);
    }

    printf("Holding %d MB for %d seconds...\n", max_mb, hold_sec);
    sleep(hold_sec);

    // Release
    for (int i = 0; i < num_blocks; i++) {
        free(blocks[i]);
    }
    free(blocks);

    printf("Memory released\n");
    return 0;
}