#include <stdio.h>
#include <stdlib.h>
#include "../src/mail.h"
int main(int argc, char **argv) {
    if (argc != 5) return 2;
    char err[200] = "";
    Mail m = {"localhost", atoi(argv[1]), "me@example.com", argv[2], "you@example.org",
              "Test report", "Hello,\n.\nbody-line\n", argv[3], argv[4]};
    int ok = mail_send(&m, err, sizeof err);
    puts(ok ? "sent" : err);
    return !ok;
}
