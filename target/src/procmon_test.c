#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdbool.h>
#include <time.h>

#ifndef VERSION
#define VERSION "dev"
#endif

#define MAX_PROCS 1024
#define MAX_CMDLINE 1024

static void get_iso_timestamp(char *buf, size_t len) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm *tm = gmtime(&ts.tv_sec);
    snprintf(buf, len, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ",
             tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
             tm->tm_hour, tm->tm_min, tm->tm_sec, ts.tv_nsec / 1000000);
}

int main(int argc, char *argv[]) {
    printf("Test procmon v%s\n", VERSION);
    
    for (int i = 0; i < 3; i++) {
        char ts[32];
        get_iso_timestamp(ts, sizeof(ts));
        printf("Iteration %d: %s\n", i, ts);
        
        // Write test file
        FILE *f = fopen("/tmp/test_snapshot.json", "w");
        if (f) {
            fprintf(f, "{\"ts\":\"%s\",\"test\":%d}\n", ts, i);
            fclose(f);
        }
        sleep(1);
    }
    
    printf("Test complete\n");
    return 0;
}