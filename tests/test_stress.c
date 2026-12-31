#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/core.h"
#include "../src/mail.h"
int main(void) {
    Period p, q; period_reset(&p, 0);
    long n = 0; while (!period_done(&p)) { period_add(&p, 1.0, n % 100, 50, 40); n++; }
    assert(n == 86400 && p.ram.peak == 99);
    assert(metric_avg(&p.ram, p.seconds) > 49.4 && metric_avg(&p.ram, p.seconds) < 49.6);
    puts("24h simulation: ok");
    srand(1);
    for (int i = 0; i < 2000; i++) {
        unsigned char b[sizeof p + 8]; size_t len = rand() % sizeof b;
        for (size_t j = 0; j < len; j++) b[j] = rand();
        FILE *f = fopen("fz.tmp", "wb"); fwrite(b, 1, len, f); fclose(f);
        assert(!period_load(&q, "fz.tmp"));
    }
    remove("fz.tmp"); puts("2000 corrupt state files rejected: ok");
    for (int i = 0; i < 200000; i++) {
        char s[300]; int len = rand() % 299;
        for (int j = 0; j < len; j++) s[j] = 1 + rand() % 255;
        s[len] = 0;
        if (email_valid(s)) assert(!strpbrk(s, "\r\n ,<>"));
    }
    puts("200000 random addresses: ok");
    Specs s; memset(&s, 'x', sizeof s);
    s.host[sizeof s.host - 1] = s.os[sizeof s.os - 1] = s.cpu[sizeof s.cpu - 1] = 0;
    s.gpu[sizeof s.gpu - 1] = s.disks[sizeof s.disks - 1] = 0; s.cores = 128; s.ram_total = 1ULL << 42;
    char *r = malloc(4096); build_report(r, 4096, &s, &p, 86400);
    assert(strstr(r, "Regards")); free(r); puts("longest specs fit in the email: ok");
    Mail m = {"127.0.0.1", 1, "a@b.co", "x", "c@d.co", "s", "b", NULL, NULL};
    char err[160]; assert(!mail_send(&m, err, sizeof err)); printf("server unreachable: %s\n", err);
    m.host = "no-such-host.invalid"; assert(!mail_send(&m, err, sizeof err)); printf("unknown host: %s\n", err);
    return 0;
}
