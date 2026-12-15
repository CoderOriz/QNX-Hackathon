/*
 * rogue_attach — QSentinel simulator S6
 * Registers a harmless path name via resmgr_attach for ~10 seconds to trigger K2_ROGUE_PATH
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/resmgr.h>
#include <errno.h>

#ifndef VERSION
#define VERSION "dev"
#endif

#define DEFAULT_PATH "/dev/qs_rogue"
#define DEFAULT_DURATION 10

// Minimal IO functions - we just need the path to exist
static int rogue_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    return _RESMGR_DEFAULT;
}

static int rogue_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb) {
    return _RESMGR_DEFAULT;
}

static const resmgr_io_funcs_t rogue_io_funcs = {
    .nfuncs = _RESMGR_IO_NFUNCS,
    .read = rogue_read,
    .write = rogue_write,
};

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s [options]\n", prog);
    fprintf(stderr, "  --path PATH     Path to register (default: %s)\n", DEFAULT_PATH);
    fprintf(stderr, "  --duration SEC  Seconds to keep path registered (default: %d)\n", DEFAULT_DURATION);
    fprintf(stderr, "  --version       Print version and exit\n");
    fprintf(stderr, "\nRegisters a resource manager path to simulate rogue PATH_ATTACH.\n");
    fprintf(stderr, "Triggers K2_ROGUE_PATH if path not in allowlist.json.\n");
}

int main(int argc, char *argv[]) {
    char path[256] = DEFAULT_PATH;
    int duration = DEFAULT_DURATION;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--path") == 0 && i + 1 < argc) {
            strncpy(path, argv[++i], sizeof(path) - 1);
        } else if (strcmp(argv[i], "--duration") == 0 && i + 1 < argc) {
            duration = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--version") == 0) {
            printf("QSentinel rogue_attach version %s\n", VERSION);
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

    printf("QSentinel rogue_attach v%s\n", VERSION);
    printf("Registering path: %s for %d seconds\n", path, duration);

    // Create dispatch context
    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        perror("dispatch_create");
        return 1;
    }

    // Initialize resource manager attributes
    resmgr_attr_t resmgr_attr = {0};
    resmgr_attr.nparts_max = 1;
    resmgr_attr.msg_max_size = 2048;

    iofunc_attr_t attr = {0};
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);

    // Attach path
    int id = resmgr_attach(dpp, &resmgr_attr, path, _FTYPE_ANY, 0,
                           &rogue_io_funcs, NULL, &attr);
    if (id == -1) {
        perror("resmgr_attach");
        fprintf(stderr, "Failed to register path %s (errno=%d)\n", path, errno);
        dispatch_destroy(dpp);
        return 1;
    }

    printf("Successfully registered path: %s (id=%d)\n", path, id);
    printf("Holding for %d seconds... (triggers K2_ROGUE_PATH)\n", duration);

    // Hold the path for the specified duration
    sleep(duration);

    // Detach
    resmgr_detach(dpp, id, _RESMGR_DETACH_ALL);
    printf("Detached path: %s\n", path);

    dispatch_destroy(dpp);
    return 0;
}