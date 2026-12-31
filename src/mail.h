#ifndef MAIL_H
#define MAIL_H
#include <stddef.h>
typedef struct {
    const char *host; int port;          /* 465 = TLS, anything else = STARTTLS, required */
    const char *from, *password, *to, *subject, *body;
    const char *attachment;              /* file path or NULL */
    const char *ca_file;                 /* NULL = system certificates (tests only) */
} Mail;
int mail_send(const Mail *m, char *err, size_t cap);   /* 1 on success */
#endif
