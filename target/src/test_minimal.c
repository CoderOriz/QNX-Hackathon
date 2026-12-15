#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdbool.h>

#define VERSION_STR "dev"

#define MAX_PROCS 1024
#define MAX_CMDLINE 1024
#define MAX_PATH 256
#define MAX_THREADS_PER_PROC 256
#define ALERT_COOLDOWN_DEFAULT 30

// Test if globals work - copy from procmon
typedef struct {
    bool enabled;
    char severity[16];
    int cooldown_seconds;
    int rss_growth_percent;
    int rss_growth_min_mb;
    int window_seconds;
    int thread_increase;
    char writable_prefixes[16][MAX_PATH];
    int num_writable_prefixes;
} rule_config_t;

typedef struct {
    rule_config_t poll[6];
} config_t;

typedef struct {
    char name[256];
    char cmdline[MAX_CMDLINE];
    int uid;
} baseline_entry_t;

typedef struct {
    int count;
    baseline_entry_t entries[MAX_PROCS];
} baseline_t;

typedef struct {
    int pid;
    int ppid;
    int uid;
    char name[256];
    char cmdline[MAX_CMDLINE];
    int nthreads;
    long long rss;
    long long as_used;
    long long priv_mem;
    long long start_time;
    struct {
        int tid;
        int state;
        int prio;
        long long stksize;
    } threads[MAX_THREADS_PER_PROC];
} proc_snapshot_t;

typedef struct {
    char ts[32];
    char host[64];
    int skipped;
    int nprocs;
    proc_snapshot_t procs[MAX_PROCS];
} snapshot_t;

config_t g_config;
baseline_t g_baseline;
int g_alert_cooldown[6] = {0};
char g_hostname[64] = "qnx-target";
char g_output_dir[MAX_PATH] = "/data/tmp/qs";

int main(int argc, char *argv[]) {
    printf("Test with full globals version %s\n", VERSION_STR);
    if (argc > 1 && strcmp(argv[1], "--version") == 0) {
        printf("QSentinel test version %s\n", VERSION_STR);
        return 0;
    }
    printf("argc=%d\n", argc);
    for (int i = 0; i < argc; i++) {
        printf("argv[%d]=%s\n", i, argv[i]);
    }
    return 0;
}