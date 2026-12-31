#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/core.h"

int main(void) {
    Period p, q;
    period_reset(&p, 1000);
    period_add(&p, 1, 20, 10, 30);
    period_add(&p, 3, 60, 50, 30);
    assert(p.seconds == 4);
    assert(metric_avg(&p.ram, p.seconds) == 50);   /* time weighted */
    assert(p.ram.peak == 60 && p.cpu.peak == 50);
    period_add(&p, 3600, 60, 50, 30);              /* laptop slept */
    assert(p.seconds == 5);
    period_add(&p, -5, 60, 50, 30);                /* clock oddity */
    assert(p.seconds == 5);
    assert(!period_done(&p));
    p.seconds = PERIOD_SECONDS;
    assert(period_done(&p));

    assert(period_save(&p, "state.tmp") && period_load(&q, "state.tmp"));
    assert(memcmp(&p, &q, sizeof p) == 0);
    FILE *f = fopen("state.tmp", "wb"); fputs("junk", f); fclose(f);
    assert(!period_load(&q, "state.tmp"));
    assert(!period_load(&q, "does-not-exist"));
    remove("state.tmp");

    assert(email_valid("a.b+c@example.co.in"));
    assert(!email_valid("") && !email_valid("a@b") && !email_valid("a b@x.com"));
    assert(!email_valid("a@x.com\r\nBcc: z@x.com") && !email_valid("a@@x.com"));
    assert(!email_valid("a@x.com,b@x.com") && !email_valid("<a@x.com>"));

    char b[32]; fmt_bytes(1536, b, sizeof b); assert(!strcmp(b, "1.5 KB"));

    Specs s = {"PC1", "Windows 11", "i3", "Intel UHD", "  C:  50% used\n", 4, 8ULL << 30};
    char r[4096]; build_report(r, sizeof r, &s, &p, 90000);
    assert(strstr(r, "PC1") && strstr(r, "8.0 GB") && strstr(r, "C:  50% used"));
    assert(strstr(r, "Memory (RAM)") && strstr(r, "Regards"));
    char tiny[16]; build_report(tiny, sizeof tiny, &s, &p, 90000);
    assert(strlen(tiny) < 16);
    puts("core: all tests passed");
    return 0;
}
