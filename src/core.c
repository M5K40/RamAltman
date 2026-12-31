#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "core.h"

#define MAGIC 0x524D4F32u

void period_reset(Period *p, int64_t now) {
    memset(p, 0, sizeof *p);
    p->magic = MAGIC;
    p->started = now;
}

static void metric_add(Metric *m, double v, double dt) {
    m->sum += v * dt;
    if (v > m->peak) m->peak = v;
}

void period_add(Period *p, double dt, double ram, double cpu, double commit) {
    if (dt <= 0) return;
    if (dt > 10) dt = 1;
    p->seconds += dt;
    metric_add(&p->ram, ram, dt);
    metric_add(&p->cpu, cpu, dt);
    metric_add(&p->commit, commit, dt);
}

int period_done(const Period *p) { return p->seconds >= PERIOD_SECONDS; }

double metric_avg(const Metric *m, double seconds) {
    return seconds > 0 ? m->sum / seconds : 0;
}

int period_save(const Period *p, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(p, sizeof *p, 1, f) == 1;
    return (fclose(f) == 0) && ok;
}

int period_load(Period *p, const char *path) {
    Period t;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int ok = fread(&t, sizeof t, 1, f) == 1;
    fclose(f);
    if (!ok || t.magic != MAGIC || !(t.seconds >= 0 && t.seconds <= PERIOD_SECONDS + 60))
        return 0;
    *p = t;
    return 1;
}

int email_valid(const char *s) {
    size_t n = strlen(s);
    if (n < 5 || n > 254) return 0;
    for (const char *c = s; *c; c++)
        if ((unsigned char)*c <= ' ' || (unsigned char)*c >= 127 || strchr(",;<>()\"\\", *c))
            return 0;
    const char *at = strchr(s, '@');
    if (!at || at == s || strchr(at + 1, '@')) return 0;
    const char *dot = strrchr(at + 1, '.');
    return dot && dot > at + 1 && dot[1] != '\0';
}

void fmt_bytes(uint64_t n, char *out, size_t cap) {
    static const char *u[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    double v = (double)n;
    int i = 0;
    while (v >= 1024 && i < 5) { v /= 1024; i++; }
    snprintf(out, cap, "%.1f %s", v, u[i]);
}

static void stamp(int64_t t, char *out, size_t cap) {
    time_t tt = (time_t)t;
    struct tm *tm = localtime(&tt);
    if (!tm || !strftime(out, cap, "%d %b %Y, %H:%M", tm)) snprintf(out, cap, "unknown");
}

void build_report(char *out, size_t cap, const Specs *s, const Period *p, int64_t now) {
    char from[40], to[40], ram[32];
    double ravg = metric_avg(&p->ram, p->seconds);
    stamp(p->started, from, sizeof from);
    stamp(now, to, sizeof to);
    fmt_bytes(s->ram_total, ram, sizeof ram);
    const char *verdict =
        ravg >= 90 ? "Critical: memory was under heavy pressure." :
        ravg >= 70 ? "Warning: memory usage was elevated." :
                     "Healthy: memory usage was within the normal range.";
    snprintf(out, cap,
        "Hello,\n\n"
        "Here is the system usage report for %s.\n\n"
        "Period      : %s to %s\n"
        "Time counted: %d h %d min\n"
        "Summary     : %s\n\n"
        "SYSTEM SPECIFICATIONS\n"
        "  Computer  : %s\n"
        "  OS        : %s\n"
        "  Processor : %s (%d logical cores)\n"
        "  RAM       : %s\n"
        "  Graphics  : %s\n\n"
        "USAGE                  Average    Peak\n"
        "  Memory (RAM)         %6.1f%%  %6.1f%%\n"
        "  Processor (CPU)      %6.1f%%  %6.1f%%\n"
        "  Commit (RAM + page)  %6.1f%%  %6.1f%%\n\n"
        "DISKS (at time of report)\n%s\n"
        "Regards,\nRAM Monitor\n",
        s->host, from, to,
        (int)(p->seconds / 3600), (int)(p->seconds / 60) % 60, verdict,
        s->host, s->os, s->cpu, s->cores, ram, s->gpu,
        ravg, p->ram.peak,
        metric_avg(&p->cpu, p->seconds), p->cpu.peak,
        metric_avg(&p->commit, p->seconds), p->commit.peak,
        s->disks);
}
