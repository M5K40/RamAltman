#include <curl/curl.h>
#include <stdio.h>
#include <time.h>
#include "mail.h"

static void date_header(char *out, size_t cap) {
    static const char *d[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
    static const char *mo[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
    time_t now = time(NULL);
    struct tm u = *gmtime(&now);
    snprintf(out, cap, "Date: %s, %02d %s %d %02d:%02d:%02d +0000", d[u.tm_wday],
             u.tm_mday, mo[u.tm_mon], u.tm_year + 1900, u.tm_hour, u.tm_min, u.tm_sec);
}

int mail_send(const Mail *m, char *err, size_t cap) {
    CURL *c = curl_easy_init();
    if (!c) { snprintf(err, cap, "could not start the mail library"); return 0; }

    char url[300], from[300], to[300], hf[320], ht[320], hs[300], hd[80];
    snprintf(url, sizeof url, "%s://%s:%d", m->port == 465 ? "smtps" : "smtp", m->host, m->port);
    snprintf(from, sizeof from, "<%s>", m->from);
    snprintf(to, sizeof to, "<%s>", m->to);
    snprintf(hf, sizeof hf, "From: %s", from);
    snprintf(ht, sizeof ht, "To: %s", to);
    snprintf(hs, sizeof hs, "Subject: %s", m->subject);
    date_header(hd, sizeof hd);

    struct curl_slist *rcpt = curl_slist_append(NULL, to), *head = NULL;
    head = curl_slist_append(head, hf);
    head = curl_slist_append(head, ht);
    head = curl_slist_append(head, hs);
    head = curl_slist_append(head, hd);

    curl_mime *mime = curl_mime_init(c);
    curl_mimepart *part = curl_mime_addpart(mime);
    curl_mime_data(part, m->body, CURL_ZERO_TERMINATED);
    curl_mime_type(part, "text/plain; charset=utf-8");
    CURLcode rc = CURLE_OK;
    if (m->attachment) {
        part = curl_mime_addpart(mime);
        rc = curl_mime_filedata(part, m->attachment);
        curl_mime_type(part, "text/plain; charset=utf-8");
        curl_mime_encoder(part, "base64");
    }

    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_USE_SSL, (long)CURLUSESSL_ALL);   /* never send in clear */
    curl_easy_setopt(c, CURLOPT_USERNAME, m->from);
    curl_easy_setopt(c, CURLOPT_PASSWORD, m->password);
    curl_easy_setopt(c, CURLOPT_MAIL_FROM, from);
    curl_easy_setopt(c, CURLOPT_MAIL_RCPT, rcpt);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, head);
    curl_easy_setopt(c, CURLOPT_MIMEPOST, mime);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    if (m->ca_file) curl_easy_setopt(c, CURLOPT_CAINFO, m->ca_file);

if (rc == CURLE_OK) rc = curl_easy_perform(c);
    if (rc != CURLE_OK) snprintf(err, cap, "%s", curl_easy_strerror(rc));

    curl_mime_free(mime);
    curl_slist_free_all(rcpt);
    curl_slist_free_all(head);
    curl_easy_cleanup(c);
    return rc == CURLE_OK;
}
