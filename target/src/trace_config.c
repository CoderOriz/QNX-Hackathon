/*
 * trace_config — QSentinel trace configuration for QNX 8.0
 * Uses TraceEvent() to enable SAT event classes and starts tracelogger daemon
 * Based on QNX SAT tutorials: all_classes, five_events
 */

#define _POSIX_C_SOURCE 200809L
#define __EXT_QNX
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/trace.h>
#include <sys/procmgr.h>

#ifndef VERSION
#define VERSION "dev"
#endif

#define TRACE_DIR "/data/tmp/qs/trace"
#define TRACELOGGER "/system/bin/tracelogger"

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s [options]\n", prog);
    fprintf(stderr, "  --duration N    Trace duration in seconds (default: 60)\n");
    fprintf(stderr, "  --output FILE   Output trace file prefix (default: trace)\n");
    fprintf(stderr, "  --buffers N     Kernel buffers per CPU (default: 100)\n");
    fprintf(stderr, "  --version       Print version and exit\n");
    fprintf(stderr, "\nEnables PROCESS, SEC, and SYSTEM classes, starts tracelogger in daemon mode.\n");
}

int enable_trace_events() {
    // Enable PROCESS class - add all events in the class
    if (TraceEvent(_NTO_TRACE_ADDCLASS, _NTO_TRACE_PROCESS) == -1) {
        perror("TraceEvent ADDCLASS PROCESS");
        return -1;
    }

    // Enable SEC class - add all events in the class
    if (TraceEvent(_NTO_TRACE_ADDCLASS, _NTO_TRACE_SEC) == -1) {
        perror("TraceEvent ADDCLASS SEC");
        return -1;
    }

    // Enable SYSTEM class - add all events in the class
    if (TraceEvent(_NTO_TRACE_ADDCLASS, _NTO_TRACE_SYSTEM) == -1) {
        perror("TraceEvent ADDCLASS SYSTEM");
        return -1;
    }

    // Start tracing
    if (TraceEvent(_NTO_TRACE_START) == -1) {
        perror("TraceEvent START");
        return -1;
    }

    printf("Trace events enabled (PROCESS, SEC, SYSTEM classes) and tracing started\n");
    return 0;
}

int disable_trace_events() {
    if (TraceEvent(_NTO_TRACE_STOP) == -1) {
        perror("TraceEvent STOP");
        return -1;
    }
    printf("Tracing stopped\n");
    return 0;
}

int start_tracelogger_daemon(const char *output_prefix, int buffers_per_cpu) {
    // tracelogger -c -d 1 -n 1000 -k buffers -f /path/trace_X.kev
    // -c: continuous mode
    // -d 1: 1 second delay between iterations
    // -n 1000: many iterations (we stop manually)
    // -k: kernel buffers per CPU
    // -f: output file

    char output_file[256];
    snprintf(output_file, sizeof(output_file), "%s/%s_%ld.kev", TRACE_DIR, output_prefix, (long)time(NULL));

    char buffers_arg[16];
    snprintf(buffers_arg, sizeof(buffers_arg), "%d", buffers_per_cpu);

    char cmd[512];
    snprintf(cmd, sizeof(cmd),
        "%s -c -d 1 -n 1000 -k %s -f %s &",
        TRACELOGGER, buffers_arg, output_file);

    int ret = system(cmd);
    if (ret != 0) {
        fprintf(stderr, "Failed to start tracelogger (system returned %d)\n", ret);
        return -1;
    }

    printf("Started tracelogger daemon, output: %s\n", output_file);
    return 0;
}

int main(int argc, char *argv[]) {
    int duration = 60;
    char output_prefix[64] = "trace";
    int buffers = 100;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--duration") == 0 && i + 1 < argc) {
            duration = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
            strncpy(output_prefix, argv[++i], sizeof(output_prefix) - 1);
        } else if (strcmp(argv[i], "--buffers") == 0 && i + 1 < argc) {
            buffers = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--version") == 0) {
            printf("QSentinel trace_config version %s\n", VERSION);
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

    // Ensure trace directory exists
    mkdir(TRACE_DIR, 0755);

    printf("QSentinel trace_config v%s\n", VERSION);
    printf("Config: duration=%ds, output_prefix=%s, buffers=%d\n", duration, output_prefix, buffers);

    // Step 1: Enable trace events via TraceEvent()
    if (enable_trace_events() != 0) {
        fprintf(stderr, "Failed to enable trace events\n");
        return 1;
    }

    // Step 2: Start tracelogger daemon
    if (start_tracelogger_daemon(output_prefix, buffers) != 0) {
        fprintf(stderr, "Failed to start tracelogger\n");
        disable_trace_events();
        return 1;
    }

    printf("Trace capture running for %d seconds...\n", duration);
    printf("Press Ctrl+C to stop early\n");

    // Wait for duration or signal
    sleep(duration);

    // Stop tracing
    disable_trace_events();

    printf("Trace capture complete. Files in %s/\n", TRACE_DIR);
    return 0;
}