/*
 * procmon — QSentinel process monitor for QNX 8.0
 * Polls /proc every second, applies rules P1–P5, writes latest.json and alerts.jsonl
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>
#include <devctl.h>
#include <sys/procfs.h>

#ifndef VERSION
#define VERSION "dev"
#endif

#define MAX_THREADS_PER_PROC 256
#define MAX_PROCS 1024
#define MAX_CMDLINE 1024
#define MAX_PATH 256
#define ALERT_COOLDOWN_DEFAULT 30

// ===== Config structures =====
typedef struct {
    bool enabled;
    char severity[16];
    int cooldown_seconds;
    // P2
    int rss_growth_percent;
    int rss_growth_min_mb;
    int window_seconds;
    // P3
    int thread_increase;
    // P4
    char writable_prefixes[16][MAX_PATH];
    int num_writable_prefixes;
} rule_config_t;

typedef struct {
    rule_config_t poll[6]; // P1-P5 (1-indexed)
} config_t;

// ===== Process snapshot (matches shared contract) =====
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

// ===== Alert (matches shared contract) =====
typedef struct {
    char ts[32];
    char id[128];
    char source[16]; // "poll" or "trace"
    char rule_id[8]; // "P1".."P5"
    char severity[16];
    int pid;
    char name[256];
    char detail[512];
    char evidence[1024];
} alert_t;

// ===== Baseline entry =====
typedef struct {
    char name[256];
    char cmdline[MAX_CMDLINE];
    int uid;
} baseline_entry_t;

typedef struct {
    int count;
    baseline_entry_t entries[MAX_PROCS];
} baseline_t;

// ===== History for growth rules =====
typedef struct {
    int pid;
    long long last_rss;
    int last_nthreads;
    time_t last_update;
} proc_history_t;

proc_history_t history[MAX_PROCS];
int history_count = 0;

// ===== Globals =====
config_t g_config;
baseline_t g_baseline;
bool g_learn_mode = false;
int g_learn_duration = 0;
bool g_monitor_mode = false;
char g_hostname[64] = "qnx-target";
int g_alert_cooldown[6] = {0}; // P1-P5
char g_output_dir[MAX_PATH] = "/data/tmp/qs";

static snapshot_t g_snapshot;

// ===== Helper functions =====
void get_iso_timestamp(char *buf, size_t len) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm *tm = gmtime(&ts.tv_sec);
    snprintf(buf, len, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ",
             tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
             tm->tm_hour, tm->tm_min, tm->tm_sec, ts.tv_nsec / 1000000);
}

void set_default_config();

int read_config(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *json = malloc(sz + 1);
    fread(json, 1, sz, f);
    json[sz] = '\0';
    fclose(f);

    // First set defaults
    set_default_config();

    // Minimal JSON parsing for our specific structure
    // Using sscanf/strstr for simplicity (no external deps)
    // Note: This is fragile but works for our known JSON format

    // Helper to extract string value after a key
    #define EXTRACT_STR(rule, key, dest, dest_size) do { \
        char *p = strstr(json, "\"" rule "\""); \
        if (p) { \
            p = strstr(p, "\"" key "\""); \
            if (p) { \
                p = strchr(p, ':'); \
                if (p) { \
                    p++; \
                    while (*p && (*p == ' ' || *p == '\t' || *p == '\"')) p++; \
                    char *end = p; \
                    while (*end && *end != '\"' && *end != ',' && *end != '}') end++; \
                    int len = end - p; \
                    if (len > 0 && len < (int)dest_size) { \
                        strncpy(dest, p, len); \
                        dest[len] = '\0'; \
                    } \
                } \
            } \
        } } while(0)

    #define EXTRACT_INT(rule, key, dest) do { \
        char *p = strstr(json, "\"" rule "\""); \
        if (p) { \
            p = strstr(p, "\"" key "\""); \
            if (p) { \
                p = strchr(p, ':'); \
                if (p) { \
                    p++; \
                    while (*p && (*p == ' ' || *p == '\t')) p++; \
                    sscanf(p, "%d", dest); \
                } \
            } \
        } } while(0)

    #define EXTRACT_BOOL(rule, key, dest) do { \
        char *p = strstr(json, "\"" rule "\""); \
        if (p) { \
            p = strstr(p, "\"" key "\""); \
            if (p) { \
                p = strchr(p, ':'); \
                if (p) { \
                    p++; \
                    while (*p && (*p == ' ' || *p == '\t')) p++; \
                    dest = (strncmp(p, "true", 4) == 0); \
                } \
            } \
        } } while(0)

    // P1
    EXTRACT_BOOL("P1_NEW_PROCESS", "enabled", g_config.poll[1].enabled);
    EXTRACT_STR("P1_NEW_PROCESS", "severity", g_config.poll[1].severity, sizeof(g_config.poll[1].severity));
    EXTRACT_INT("P1_NEW_PROCESS", "cooldown_seconds", &g_config.poll[1].cooldown_seconds);

    // P2
    EXTRACT_BOOL("P2_MEM_GROWTH", "enabled", g_config.poll[2].enabled);
    EXTRACT_STR("P2_MEM_GROWTH", "severity", g_config.poll[2].severity, sizeof(g_config.poll[2].severity));
    EXTRACT_INT("P2_MEM_GROWTH", "rss_growth_percent", &g_config.poll[2].rss_growth_percent);
    EXTRACT_INT("P2_MEM_GROWTH", "rss_growth_min_mb", &g_config.poll[2].rss_growth_min_mb);
    EXTRACT_INT("P2_MEM_GROWTH", "window_seconds", &g_config.poll[2].window_seconds);
    EXTRACT_INT("P2_MEM_GROWTH", "cooldown_seconds", &g_config.poll[2].cooldown_seconds);

    // P3
    EXTRACT_BOOL("P3_THREAD_SPIKE", "enabled", g_config.poll[3].enabled);
    EXTRACT_STR("P3_THREAD_SPIKE", "severity", g_config.poll[3].severity, sizeof(g_config.poll[3].severity));
    EXTRACT_INT("P3_THREAD_SPIKE", "thread_increase", &g_config.poll[3].thread_increase);
    EXTRACT_INT("P3_THREAD_SPIKE", "window_seconds", &g_config.poll[3].window_seconds);
    EXTRACT_INT("P3_THREAD_SPIKE", "cooldown_seconds", &g_config.poll[3].cooldown_seconds);

    // P4
    EXTRACT_BOOL("P4_SUSPECT_PATH", "enabled", g_config.poll[4].enabled);
    EXTRACT_STR("P4_SUSPECT_PATH", "severity", g_config.poll[4].severity, sizeof(g_config.poll[4].severity));
    EXTRACT_INT("P4_SUSPECT_PATH", "cooldown_seconds", &g_config.poll[4].cooldown_seconds);
    // Parse writable_prefixes array
    char *prefixes_start = strstr(json, "\"writable_prefixes\"");
    if (prefixes_start) {
        prefixes_start = strchr(prefixes_start, '[');
        if (prefixes_start) {
            prefixes_start++;
            int idx = 0;
            while (*prefixes_start && *prefixes_start != ']' && idx < 16) {
                while (*prefixes_start && (*prefixes_start == ' ' || *prefixes_start == '"' || *prefixes_start == ',')) prefixes_start++;
                if (*prefixes_start == ']' || *prefixes_start == '\0') break;
                char *end = prefixes_start;
                while (*end && *end != '"' && *end != ',' && *end != ']') end++;
                int len = end - prefixes_start;
                if (len > 0 && len < MAX_PATH) {
                    strncpy(g_config.poll[4].writable_prefixes[idx], prefixes_start, len);
                    g_config.poll[4].writable_prefixes[idx][len] = '\0';
                    idx++;
                }
                prefixes_start = end;
            }
            g_config.poll[4].num_writable_prefixes = idx;
        }
    }
    if (g_config.poll[4].cooldown_seconds == 0) g_config.poll[4].cooldown_seconds = 30;

    // P5
    EXTRACT_BOOL("P5_ROOT_NEW", "enabled", g_config.poll[5].enabled);
    EXTRACT_STR("P5_ROOT_NEW", "severity", g_config.poll[5].severity, sizeof(g_config.poll[5].severity));
    EXTRACT_INT("P5_ROOT_NEW", "cooldown_seconds", &g_config.poll[5].cooldown_seconds);

    free(json);
    return 0;
}

void set_default_config() {
    for (int i = 1; i <= 5; i++) {
        g_config.poll[i].enabled = true;
        strcpy(g_config.poll[i].severity, i == 4 || i == 5 ? "HIGH" : "MEDIUM");
        g_config.poll[i].cooldown_seconds = ALERT_COOLDOWN_DEFAULT;
    }
    g_config.poll[2].rss_growth_percent = 50;
    g_config.poll[2].rss_growth_min_mb = 5;
    g_config.poll[2].window_seconds = 10;
    g_config.poll[3].thread_increase = 10;
    g_config.poll[3].window_seconds = 5;
    strcpy(g_config.poll[4].writable_prefixes[0], "/tmp");
    strcpy(g_config.poll[4].writable_prefixes[1], "/data/tmp");
    g_config.poll[4].num_writable_prefixes = 2;
}

int load_baseline(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *json = malloc(sz + 1);
    fread(json, 1, sz, f);
    json[sz] = '\0';
    fclose(f);

    memset(&g_baseline, 0, sizeof(g_baseline));
    char *procs_start = strstr(json, "\"procs\"");
    if (procs_start) {
        procs_start = strchr(procs_start, '[');
        if (procs_start) {
            // Walk one {...} object at a time. (The old loop dereferenced
            // NULL after the final '}': strchr found no more '}', then
            // while (*procs_start ...) crashed - monitor mode SIGSEGV.)
            char *cursor = procs_start + 1;
            while ((cursor = strchr(cursor, '{')) != NULL) {
                char *obj_end = strchr(cursor, '}');
                if (!obj_end) break;
                baseline_entry_t entry = {0};

                char *name_start = strstr(cursor, "\"name\":");
                if (name_start && name_start < obj_end) {
                    name_start = strchr(name_start, ':');
                    if (name_start && name_start < obj_end) {
                        name_start = strchr(name_start, '"');
                        if (name_start && name_start < obj_end) {
                            char *name_end = strchr(name_start + 1, '"');
                            if (name_end && name_end < obj_end) {
                                int len = name_end - (name_start + 1);
                                if (len > 0 && len < 256) strncpy(entry.name, name_start + 1, len);
                            }
                        }
                    }
                }
                char *cmdline_start = strstr(cursor, "\"cmdline\":");
                if (cmdline_start && cmdline_start < obj_end) {
                    cmdline_start = strchr(cmdline_start, ':');
                    if (cmdline_start && cmdline_start < obj_end) {
                        cmdline_start = strchr(cmdline_start, '"');
                        if (cmdline_start && cmdline_start < obj_end) {
                            char *cmdline_end = strchr(cmdline_start + 1, '"');
                            if (cmdline_end && cmdline_end < obj_end) {
                                int len = cmdline_end - (cmdline_start + 1);
                                if (len > 0 && len < MAX_CMDLINE) strncpy(entry.cmdline, cmdline_start + 1, len);
                            }
                        }
                    }
                }
                char *uid_start = strstr(cursor, "\"uid\":");
                if (uid_start && uid_start < obj_end) {
                    sscanf(uid_start, "%*[^0-9]%d", &entry.uid);
                }
                if (entry.name[0] && g_baseline.count < MAX_PROCS) {
                    g_baseline.entries[g_baseline.count++] = entry;
                }
                cursor = obj_end + 1;
            }
        }
    }
    free(json);
    return 0;
}

int save_baseline(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "{\n  \"procs\": [\n");
    for (int i = 0; i < g_baseline.count; i++) {
        fprintf(f, "    {\"name\": \"%s\", \"cmdline\": \"%s\", \"uid\": %d}%s\n",
                g_baseline.entries[i].name,
                g_baseline.entries[i].cmdline,
                g_baseline.entries[i].uid,
                (i == g_baseline.count - 1) ? "" : ",");
    }
    fprintf(f, "  ]\n}\n");
    fclose(f);
    return 0;
}

bool baseline_contains(const char *name, const char *cmdline, int uid) {
    for (int i = 0; i < g_baseline.count; i++) {
        if (g_baseline.entries[i].uid == uid &&
            strcmp(g_baseline.entries[i].name, name) == 0 &&
            strcmp(g_baseline.entries[i].cmdline, cmdline) == 0) {
            return true;
        }
    }
    return false;
}

void add_to_baseline(const char *name, const char *cmdline, int uid) {
    if (g_baseline.count < MAX_PROCS && !baseline_contains(name, cmdline, uid)) {
        strncpy(g_baseline.entries[g_baseline.count].name, name, 255);
        strncpy(g_baseline.entries[g_baseline.count].cmdline, cmdline, MAX_CMDLINE - 1);
        g_baseline.entries[g_baseline.count].uid = uid;
        g_baseline.count++;
    }
}

proc_history_t *get_history(int pid) {
    for (int i = 0; i < history_count; i++) {
        if (history[i].pid == pid) return &history[i];
    }
    if (history_count < MAX_PROCS) {
        history[history_count].pid = pid;
        history[history_count].last_rss = 0;
        history[history_count].last_nthreads = 0;
        history[history_count].last_update = 0;
        return &history[history_count++];
    }
    return NULL;
}

// ===== Alert emission =====
void emit_alert(const char *rule_id, const char *severity, int pid,
                const char *name, const char *detail, const char *evidence) {
    int rule_idx = rule_id[1] - '0';
    if (rule_idx >= 1 && rule_idx <= 5 && g_alert_cooldown[rule_idx] > 0) {
        return; // cooldown active
    }
    if (rule_idx >= 1 && rule_idx <= 5) {
        g_alert_cooldown[rule_idx] = g_config.poll[rule_idx].cooldown_seconds;
    }

    alert_t alert = {0};
    get_iso_timestamp(alert.ts, sizeof(alert.ts));
    snprintf(alert.id, sizeof(alert.id), "%s-%s-%d", alert.ts, rule_id, pid);
    strcpy(alert.source, "poll");
    strncpy(alert.rule_id, rule_id, sizeof(alert.rule_id) - 1);
    strncpy(alert.severity, severity, sizeof(alert.severity) - 1);
    alert.pid = pid;
    strncpy(alert.name, name, sizeof(alert.name) - 1);
    strncpy(alert.detail, detail, sizeof(alert.detail) - 1);
    strncpy(alert.evidence, evidence, sizeof(alert.evidence) - 1);

    char path[MAX_PATH];
    snprintf(path, sizeof(path), "%s/alerts.jsonl", g_output_dir);
    FILE *f = fopen(path, "a");
    if (f) {
        fprintf(f, "{\"ts\":\"%s\",\"id\":\"%s\",\"source\":\"%s\",\"rule_id\":\"%s\","
                "\"severity\":\"%s\",\"pid\":%d,\"name\":\"%s\",\"detail\":\"%s\","
                "\"evidence\":%s}\n",
                alert.ts, alert.id, alert.source, alert.rule_id,
                alert.severity, alert.pid, alert.name, alert.detail, alert.evidence);
        fclose(f);
    }
}

// ===== Rules implementation =====
void check_rules(proc_snapshot_t *proc, proc_history_t *hist, time_t now) {
    // Never alert on (or learn) ourselves: our cmdline differs between
    // --learn and --monitor, so self-alerts would burn the per-rule
    // cooldown slots and starve every real P1/P4/P5 alert.
    if (proc->pid == getpid()) return;

    // Learn mode: add all processes to baseline
    if (g_learn_mode) {
        add_to_baseline(proc->name, proc->cmdline, proc->uid);
    }

    // P1: NEW_PROCESS (only in monitor mode)
    if (g_config.poll[1].enabled && g_monitor_mode) {
        if (!baseline_contains(proc->name, proc->cmdline, proc->uid)) {
            char evidence[1024];
            snprintf(evidence, sizeof(evidence),
                    "{\"name\":\"%s\",\"cmdline\":\"%s\",\"uid\":%d}",
                    proc->name, proc->cmdline, proc->uid);
            emit_alert("P1", g_config.poll[1].severity, proc->pid, proc->name,
                      "New process not in baseline", evidence);
        }
    }

    // P5: ROOT_NEW (check before P1 to avoid duplicate for root)
    if (g_config.poll[5].enabled && g_monitor_mode && proc->uid == 0) {
        if (!baseline_contains(proc->name, proc->cmdline, proc->uid)) {
            char evidence[1024];
            snprintf(evidence, sizeof(evidence),
                    "{\"name\":\"%s\",\"cmdline\":\"%s\",\"uid\":0}",
                    proc->name, proc->cmdline);
            emit_alert("P5", g_config.poll[5].severity, proc->pid, proc->name,
                      "New root process not in baseline", evidence);
        }
    }

    // P2: MEM_GROWTH
    if (g_config.poll[2].enabled && hist->last_rss > 0 && hist->last_update > 0) {
        long long rss_growth = proc->rss - hist->last_rss;
        long long min_growth_bytes = (long long)g_config.poll[2].rss_growth_min_mb * 1024 * 1024;
        long long pct_growth = (hist->last_rss > 0) ? (rss_growth * 100 / hist->last_rss) : 0;
        time_t dt = now - hist->last_update;
        if (dt <= g_config.poll[2].window_seconds && dt > 0 &&
            rss_growth > min_growth_bytes && pct_growth > g_config.poll[2].rss_growth_percent) {
            char evidence[1024];
            snprintf(evidence, sizeof(evidence),
                    "{\"rss\":%lld,\"prev_rss\":%lld,\"growth_bytes\":%lld,\"growth_percent\":%lld,\"window_sec\":%ld}",
                    proc->rss, hist->last_rss, rss_growth, pct_growth, (long)dt);
            emit_alert("P2", g_config.poll[2].severity, proc->pid, proc->name,
                      "Memory growth exceeds threshold", evidence);
        }
    }

    // P3: THREAD_SPIKE
    if (g_config.poll[3].enabled && hist->last_nthreads > 0 && hist->last_update > 0) {
        int thread_growth = proc->nthreads - hist->last_nthreads;
        time_t dt = now - hist->last_update;
        if (dt <= g_config.poll[3].window_seconds && dt > 0 &&
            thread_growth >= g_config.poll[3].thread_increase) {
            char evidence[1024];
            snprintf(evidence, sizeof(evidence),
                    "{\"nthreads\":%d,\"prev_nthreads\":%d,\"growth\":%d,\"window_sec\":%ld}",
                    proc->nthreads, hist->last_nthreads, thread_growth, (long)dt);
            emit_alert("P3", g_config.poll[3].severity, proc->pid, proc->name,
                      "Thread count spike exceeds threshold", evidence);
        }
    }

    // P4: SUSPECT_PATH
    if (g_config.poll[4].enabled) {
        for (int i = 0; i < g_config.poll[4].num_writable_prefixes; i++) {
            if (strncmp(proc->cmdline, g_config.poll[4].writable_prefixes[i],
                       strlen(g_config.poll[4].writable_prefixes[i])) == 0) {
                char evidence[1024];
                snprintf(evidence, sizeof(evidence),
                        "{\"cmdline\":\"%s\",\"matched_prefix\":\"%s\"}",
                        proc->cmdline, g_config.poll[4].writable_prefixes[i]);
                emit_alert("P4", g_config.poll[4].severity, proc->pid, proc->name,
                          "Process executed from writable path", evidence);
                break;
            }
        }
    }
}

// ===== Snapshot writing =====
void write_snapshot(snapshot_t *snap) {
    char tmp_path[MAX_PATH];
    char final_path[MAX_PATH];
    snprintf(tmp_path, sizeof(tmp_path), "%s/latest.json.tmp", g_output_dir);
    snprintf(final_path, sizeof(final_path), "%s/latest.json", g_output_dir);

    FILE *f = fopen(tmp_path, "w");
    if (!f) return;

    fprintf(f, "{\n  \"ts\": \"%s\",\n  \"host\": \"%s\",\n  \"skipped\": %d,\n  \"procs\": [\n",
            snap->ts, snap->host, snap->skipped);
    for (int i = 0; i < snap->nprocs; i++) {
        proc_snapshot_t *p = &snap->procs[i];
        fprintf(f, "    {\n      \"pid\": %d,\n      \"ppid\": %d,\n      \"uid\": %d,\n"
                "      \"name\": \"%s\",\n      \"cmdline\": \"%s\",\n"
                "      \"nthreads\": %d,\n      \"rss\": %lld,\n      \"as_used\": %lld,\n"
                "      \"priv_mem\": %lld,\n      \"start_time\": %lld,\n      \"threads\": [\n",
                p->pid, p->ppid, p->uid, p->name, p->cmdline,
                p->nthreads, p->rss, p->as_used, p->priv_mem, p->start_time);
        for (int t = 0; t < p->nthreads && t < MAX_THREADS_PER_PROC; t++) {
            fprintf(f, "        {\"tid\": %d, \"state\": %d, \"prio\": %d, \"stksize\": %lld}%s\n",
                    p->threads[t].tid, p->threads[t].state, p->threads[t].prio, p->threads[t].stksize,
                    (t == p->nthreads - 1) ? "" : ",");
        }
        fprintf(f, "      ]\n    }%s\n", (i == snap->nprocs - 1) ? "" : ",");
    }
    fprintf(f, "  ]\n}\n");
    fclose(f);
    rename(tmp_path, final_path);
}

// ===== Process enumeration =====
int read_proc_info(int pid, proc_snapshot_t *out) {
    char path[MAX_PATH];
    snprintf(path, sizeof(path), "/proc/%d/ctl", pid);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;

    procfs_info info;
    procfs_asinfo asinfo;
    memset(&info, 0, sizeof(info));
    memset(&asinfo, 0, sizeof(asinfo));

    if (devctl(fd, DCMD_PROC_INFO, &info, sizeof(info), NULL) != EOK) {
        close(fd);
        return -1;
    }
    devctl(fd, DCMD_PROC_ASINFO, &asinfo, sizeof(asinfo), NULL);

    // cmdline
    char cmdline[MAX_CMDLINE] = "";
    snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
    int cfd = open(path, O_RDONLY);
    if (cfd >= 0) {
        ssize_t n = read(cfd, cmdline, sizeof(cmdline) - 1);
        if (n > 0) {
            cmdline[n] = '\0';
            // Replace nulls with spaces for readability
            for (int i = 0; i < n; i++) if (cmdline[i] == '\0') cmdline[i] = ' ';
        }
        close(cfd);
    }

    out->pid = info.pid;
    out->ppid = info.parent;
    out->uid = info.uid;
    strncpy(out->name, info.pid == 1 ? "procnto-smp-instr" : "", 255);
    // Try to get name from cmdline first token
    if (cmdline[0]) {
        char *space = strchr(cmdline, ' ');
        if (space) *space = '\0';
        strncpy(out->name, cmdline, 255);
        if (space) *space = ' ';
    }
    strncpy(out->cmdline, cmdline, MAX_CMDLINE - 1);
    out->nthreads = info.num_threads;
    out->rss = asinfo.rss;
    out->as_used = asinfo.as_used;
    out->priv_mem = info.private_mem;
    out->start_time = info.start_time;

    // Threads
    int max_threads = info.num_threads > MAX_THREADS_PER_PROC ? MAX_THREADS_PER_PROC : info.num_threads;
    for (int t = 1; t <= max_threads; t++) {
        procfs_status status;
        memset(&status, 0, sizeof(status));
        status.tid = t;
        if (devctl(fd, DCMD_PROC_TIDSTATUS, &status, sizeof(status), NULL) == EOK) {
            out->threads[t-1].tid = status.tid;
            out->threads[t-1].state = status.state;
            out->threads[t-1].prio = status.priority;
            out->threads[t-1].stksize = status.stksize;
        } else {
            out->threads[t-1].tid = t;
            out->threads[t-1].state = -1;
            out->threads[t-1].prio = -1;
            out->threads[t-1].stksize = 0;
        }
    }
    out->nthreads = max_threads;

    close(fd);
    return 0;
}

// ===== Main loop =====
void decrement_cooldowns() {
    for (int i = 1; i <= 5; i++) {
        if (g_alert_cooldown[i] > 0) g_alert_cooldown[i]--;
    }
}

int main(int argc, char *argv[]) {
    // Parse args
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--learn") == 0) {
            g_learn_mode = true;
            if (i + 1 < argc) g_learn_duration = atoi(argv[++i]);
            else g_learn_duration = 60;
        } else if (strcmp(argv[i], "--monitor") == 0) {
            g_monitor_mode = true;
        } else if (strcmp(argv[i], "--version") == 0) {
            printf("QSentinel procmon version %s\n", VERSION);
            return 0;
        } else if (strcmp(argv[i], "--output-dir") == 0 && i + 1 < argc) {
            strncpy(g_output_dir, argv[++i], MAX_PATH - 1);
        }
    }

    if (!g_learn_mode && !g_monitor_mode) {
        fprintf(stderr, "Usage: %s [--learn SECONDS] [--monitor] [--version] [--output-dir DIR]\n", argv[0]);
        return 1;
    }

    if (g_monitor_mode) {
        char baseline_path[MAX_PATH];
        snprintf(baseline_path, sizeof(baseline_path), "%s/baseline.json", g_output_dir);
        if (load_baseline(baseline_path) != 0) {
            fprintf(stderr, "ERROR: baseline.json not found at %s. Run --learn first.\n", baseline_path);
            return 2;
        }
        printf("Loaded baseline with %d entries\n", g_baseline.count);
    }

    // Load config
    char config_path[MAX_PATH];
    snprintf(config_path, sizeof(config_path), "%s/rules.json", g_output_dir);
    if (read_config(config_path) != 0) {
        fprintf(stderr, "Warning: could not read %s, using defaults\n", config_path);
        set_default_config();
    }

    // Ensure output dir exists
    mkdir(g_output_dir, 0755);
    char trace_dir[MAX_PATH];
    snprintf(trace_dir, sizeof(trace_dir), "%s/trace", g_output_dir);
    mkdir(trace_dir, 0755);
    char sim_dir[MAX_PATH];
    snprintf(sim_dir, sizeof(sim_dir), "%s/sim", g_output_dir);
    mkdir(sim_dir, 0755);

    if (g_learn_mode) {
        printf("Learn mode: recording baseline for %d seconds...\n", g_learn_duration);
    } else {
        printf("Monitor mode started\n");
    }

    time_t learn_end = g_learn_mode ? (time(NULL) + g_learn_duration) : 0;

    while (1) {
        time_t now = time(NULL);
        if (g_learn_mode && now >= learn_end) {
            // Save baseline
            char baseline_path[MAX_PATH];
            snprintf(baseline_path, sizeof(baseline_path), "%s/baseline.json", g_output_dir);
            if (save_baseline(baseline_path) == 0) {
                printf("Baseline saved with %d entries\n", g_baseline.count);
            }
            break;
        }

        memset(&g_snapshot, 0, sizeof(g_snapshot));
        get_iso_timestamp(g_snapshot.ts, sizeof(g_snapshot.ts));
        strncpy(g_snapshot.host, g_hostname, sizeof(g_snapshot.host) - 1);

        DIR *d = opendir("/proc");
        if (!d) {
            perror("opendir /proc");
            sleep(1);
            continue;
        }

        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            int pid = atoi(ent->d_name);
            if (pid <= 0) continue;

            proc_snapshot_t proc;
            if (read_proc_info(pid, &proc) == 0) {
                if (g_snapshot.nprocs < MAX_PROCS) {
                    g_snapshot.procs[g_snapshot.nprocs++] = proc;

                    proc_history_t *hist = get_history(pid);
                    if (hist) {
                        check_rules(&proc, hist, now);
                        hist->last_rss = proc.rss;
                        hist->last_nthreads = proc.nthreads;
                        hist->last_update = now;
                    }
                } else {
                    g_snapshot.skipped++;
                }
            } else {
                g_snapshot.skipped++;
            }
        }
        closedir(d);

        write_snapshot(&g_snapshot);
        decrement_cooldowns();
        sleep(1);
    }

    return 0;
}