#ifndef CORE_H
#define CORE_H
#include <stddef.h>
#include <stdint.h>

#define PERIOD_SECONDS 86400.0
#define HISTORY_LEN 60

typedef struct { double sum, peak; } Metric;

typedef struct {
    uint32_t magic;
    double seconds;          /* active time counted in this period */
    int64_t started;         /* wall clock at start of period */
    Metric ram, cpu, commit;
} Period;

typedef struct {
    char host[64], os[96], cpu[96], gpu[256], disks[1024];
    int cores;
    uint64_t ram_total;
} Specs;

void period_reset(Period *p, int64_t now);
/* Adds one sample covering dt seconds. Gaps over 10 s (sleep) count as 1 s. */
void period_add(Period *p, double dt, double ram, double cpu, double commit);
int period_done(const Period *p);
double metric_avg(const Metric *m, double seconds);
int period_save(const Period *p, const char *path);   /* 1 on success */
int period_load(Period *p, const char *path);         /* 0 if missing/corrupt */
int email_valid(const char *s);
void fmt_bytes(uint64_t n, char *out, size_t cap);
void build_report(char *out, size_t cap, const Specs *s, const Period *p, int64_t now);
#endif
