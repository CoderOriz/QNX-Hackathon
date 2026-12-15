/*
 * threadhog — QSentinel simulator helper S3
 * Creates 20 idle threads quickly, holds for 20 seconds
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <pthread.h>

#ifndef VERSION
#define VERSION "dev"
#endif

#define DEFAULT_THREADS 20
#define HOLD_SECONDS 20

static void *idle_thread(void *arg) {
    // Just sleep until cancelled
    while (1) {
        sleep(60);
    }
    return NULL;
}

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s [options]\n", prog);
    fprintf(stderr, "  --threads N     Number of threads to create (default: %d)\n", DEFAULT_THREADS);
    fprintf(stderr, "  --hold-sec N    Hold time in seconds (default: %d)\n", HOLD_SECONDS);
    fprintf(stderr, "  --version       Print version and exit\n");
    fprintf(stderr, "\nCreates idle threads quickly, holds, then exits.\n");
    fprintf(stderr, "Triggers P3_THREAD_SPIKE.\n");
}

int main(int argc, char *argv[]) {
    int num_threads = DEFAULT_THREADS;
    int hold_sec = HOLD_SECONDS;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--threads") == 0 && i + 1 < argc) {
            num_threads = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--hold-sec") == 0 && i + 1 < argc) {
            hold_sec = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--version") == 0) {
            printf("QSentinel threadhog version %s\n", VERSION);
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

    if (num_threads > 256) num_threads = 256;

    printf("QSentinel threadhog v%s\n", VERSION);
    printf("Creating %d threads, holding %d seconds\n", num_threads, hold_sec);

    pthread_t *threads = calloc(num_threads, sizeof(pthread_t));
    if (!threads) {
        perror("calloc");
        return 1;
    }

    for (int i = 0; i < num_threads; i++) {
        if (pthread_create(&threads[i], NULL, idle_thread, NULL) != 0) {
            fprintf(stderr, "Failed to create thread %d\n", i);
            num_threads = i;
            break;
        }
    }

    printf("Created %d threads\n", num_threads);
    sleep(hold_sec);

    // Cancel threads (they're in sleep, so pthread_cancel won't wake them immediately)
    // Just exit - process termination will clean up
    free(threads);
    return 0;
}