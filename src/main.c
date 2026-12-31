/* RAM Monitor: Windows terminal UI with a usage report emailed every 24 h of runtime. */
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <psapi.h>
#include <wincred.h>
#include <shlobj.h>
#include <process.h>
#include <conio.h>
#include <curl/curl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "core.h"
#include "mail.h"

#define CRED_NAME "RamMonitor:smtp"
#define RUN_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RETRY_MS 300000ULL
#define GRAPH_ROWS 5

typedef struct { char host[128], from[256], to[256], password[256]; int port; } Config;

static char g_dir[MAX_PATH], g_status[256] = "Ready";
static CRITICAL_SECTION g_lock;
static volatile LONG g_sending;
static Period g_period;
static Specs g_specs;
static HANDLE g_out;

static void set_status(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    EnterCriticalSection(&g_lock);
    vsnprintf(g_status, sizeof g_status, fmt, a);
    LeaveCriticalSection(&g_lock);
    va_end(a);
}

static void path_in(char *out, const char *name) { snprintf(out, MAX_PATH, "%s\\%s", g_dir, name); }

static void save_state(void) {
    char path[MAX_PATH], tmp[MAX_PATH];
    path_in(path, "state.bin");
    path_in(tmp, "state.tmp");
    EnterCriticalSection(&g_lock);
    if (period_save(&g_period, tmp)) MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
    LeaveCriticalSection(&g_lock);
}

/* ---------- specs ---------- */
static void reg_string(const char *key, const char *name, char *out, DWORD cap) {
    if (RegGetValueA(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, NULL, out, &cap))
        snprintf(out, cap, "unknown");
}

static void disk_info(char *out, size_t cap) {
    size_t n = 0;
    DWORD mask = GetLogicalDrives();
    out[0] = 0;
    for (int i = 0; i < 26 && n < cap; i++) {
        char root[] = {(char)('A' + i), ':', '\\', 0};
        ULARGE_INTEGER avail, total, freeb;
        if (!(mask & (1u << i)) || GetDriveTypeA(root) != DRIVE_FIXED) continue;
        if (!GetDiskFreeSpaceExA(root, &avail, &total, &freeb) || !total.QuadPart) continue;
        char t[32], u[32];
        fmt_bytes(total.QuadPart, t, sizeof t);
        fmt_bytes(total.QuadPart - freeb.QuadPart, u, sizeof u);
        n += snprintf(out + n, cap - n, "  %c:  %s used of %s (%.1f%%)\n", 'A' + i, u, t,
                      100.0 * (total.QuadPart - freeb.QuadPart) / total.QuadPart);
    }
}

static void load_specs(void) {
    DWORD n = sizeof g_specs.host;
    if (!GetComputerNameA(g_specs.host, &n)) strcpy(g_specs.host, "this PC");
    reg_string("HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString",
               g_specs.cpu, sizeof g_specs.cpu);
    char build[16];
    reg_string("SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "CurrentBuildNumber", build, sizeof build);
    int b = atoi(build);
    snprintf(g_specs.os, sizeof g_specs.os, "Windows %s (build %d)",
             b >= 22000 ? "11" : b >= 10240 ? "10" : "", b);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    g_specs.cores = (int)si.dwNumberOfProcessors;
    MEMORYSTATUSEX m = {.dwLength = sizeof m};
    GlobalMemoryStatusEx(&m);
    g_specs.ram_total = m.ullTotalPhys;

    DISPLAY_DEVICEA d = {.cb = sizeof d};
    g_specs.gpu[0] = 0;
    for (DWORD i = 0; EnumDisplayDevicesA(NULL, i, &d, 0); i++) {
        size_t len = strlen(g_specs.gpu);
        if (!strstr(g_specs.gpu, d.DeviceString))
            snprintf(g_specs.gpu + len, sizeof g_specs.gpu - len, "%s%s", len ? ", " : "", d.DeviceString);
    }
    disk_info(g_specs.disks, sizeof g_specs.disks);
}

/* ---------- live metrics ---------- */
static unsigned long long u64(FILETIME f) { return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime; }

static double cpu_percent(void) {
    static unsigned long long pi, pt;
    static double last;
    FILETIME i, k, u;
    if (!GetSystemTimes(&i, &k, &u)) return last;
    unsigned long long idle = u64(i), total = u64(k) + u64(u);   /* kernel includes idle */
    if (pt && total > pt) last = 100.0 * (1.0 - (double)(idle - pi) / (double)(total - pt));
    pi = idle;
    pt = total;
    return last < 0 ? 0 : last > 100 ? 100 : last;
}

/* ---------- config ---------- */
static int load_config(Config *c) {
    char path[MAX_PATH], port[16];
    path_in(path, "config.txt");
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char *dst[] = {c->host, port, c->from, c->to};
    int cap[] = {sizeof c->host, sizeof port, sizeof c->from, sizeof c->to}, ok = 1;
    for (int i = 0; i < 4 && ok; i++) {
        ok = fgets(dst[i], cap[i], f) != NULL;
        if (ok) dst[i][strcspn(dst[i], "\r\n")] = 0;
    }
    fclose(f);
    if (!ok || !email_valid(c->from) || !email_valid(c->to)) return 0;
    c->port = atoi(port);

    PCREDENTIALA cr;
    if (!CredReadA(CRED_NAME, CRED_TYPE_GENERIC, 0, &cr)) return 0;
    size_t n = cr->CredentialBlobSize < sizeof c->password - 1 ? cr->CredentialBlobSize : sizeof c->password - 1;
    memcpy(c->password, cr->CredentialBlob, n);
    c->password[n] = 0;
    CredFree(cr);
    return n > 0;
}

static void read_line(const char *prompt, const char *def, char *out, size_t cap, int secret) {
    size_t n = 0;
    if (def) printf("%s [%s]: ", prompt, def); else printf("%s: ", prompt);
    fflush(stdout);
    for (;;) {
        int ch = _getch();
        if (ch == '\r') break;
        if (ch == 3) exit(0);
        if (ch == 0 || ch == 0xE0) { _getch(); continue; }
        if (ch == '\b') { if (n) { n--; printf("\b \b"); } }
        else if (ch >= ' ' && ch < 127 && n + 1 < cap) { out[n++] = (char)ch; putchar(secret ? '*' : ch); }
        fflush(stdout);
    }
    out[n] = 0;
    if (!n && def) snprintf(out, cap, "%s", def);
    putchar('\n');
}

static void set_autostart(int on) {
    HKEY k;
    char exe[MAX_PATH], cmd[MAX_PATH + 3];
    if (RegOpenKeyExA(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k)) return;
    GetModuleFileNameA(NULL, exe, sizeof exe);
    snprintf(cmd, sizeof cmd, "\"%s\"", exe);
    if (on) RegSetValueExA(k, "RamMonitor", 0, REG_SZ, (BYTE *)cmd, (DWORD)strlen(cmd) + 1);
    else RegDeleteValueA(k, "RamMonitor");
    RegCloseKey(k);
}

/* Off while running (a selection freezes output); on in setup so passwords can be pasted. */
static void quick_edit(int on) {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(in, &mode);
    mode = on ? mode | ENABLE_QUICK_EDIT_MODE : mode & ~ENABLE_QUICK_EDIT_MODE;
    SetConsoleMode(in, mode | ENABLE_EXTENDED_FLAGS);
}

static void setup(Config *c) {
    Config n = {0};
    quick_edit(1);
    char port[16], yes[8];
    printf("\x1b[2J\x1b[H\x1b[?25h=== RAM Monitor setup ===\n\n"
           "Gmail needs an App Password, not your normal password.\n\n");
    read_line("SMTP server", "smtp.gmail.com", n.host, sizeof n.host, 0);
    read_line("SMTP port (465 or 587)", "465", port, sizeof port, 0);
    n.port = atoi(port);
    do read_line("Sender email", NULL, n.from, sizeof n.from, 0); while (!email_valid(n.from));
    do read_line("App password", NULL, n.password, sizeof n.password, 1); while (!n.password[0]);
    do read_line("Send reports to", NULL, n.to, sizeof n.to, 0); while (!email_valid(n.to));
    if (!strcmp(n.host, "smtp.gmail.com")) {        /* Google shows app passwords with spaces */
        char *w = n.password;
        for (char *r = n.password; *r; r++) if (*r != ' ') *w++ = *r;
        *w = 0;
    }
    read_line("Start with Windows? (y/n)", "y", yes, sizeof yes, 0);
    set_autostart(yes[0] == 'y' || yes[0] == 'Y');

    char path[MAX_PATH];
    path_in(path, "config.txt");
    FILE *f = fopen(path, "w");
    if (f) { fprintf(f, "%s\n%d\n%s\n%s\n", n.host, n.port, n.from, n.to); fclose(f); }
    CREDENTIALA cr = {.Type = CRED_TYPE_GENERIC, .TargetName = CRED_NAME, .UserName = n.from,
                      .CredentialBlob = (BYTE *)n.password, .CredentialBlobSize = (DWORD)strlen(n.password),
                      .Persist = CRED_PERSIST_LOCAL_MACHINE};
    if (!f || !CredWriteA(&cr, 0)) set_status("Could not save settings; they will be asked again");
    else set_status("Settings saved. Press E to send a first email and check them");
    *c = n;
    quick_edit(0);
    printf("\x1b[2J\x1b[?25l");
}

/* ---------- reports and sending ---------- */
static int write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    int ok = fputs(text, f) >= 0;
    return (fclose(f) == 0) && ok;
}

static void make_report(char *out, size_t cap) {
    disk_info(g_specs.disks, sizeof g_specs.disks);
    build_report(out, cap, &g_specs, &g_period, (int64_t)time(NULL));
}

static void report_name(char *out, size_t cap, const char *prefix) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    snprintf(out, cap, "%s_%04d%02d%02d_%02d%02d%02d.txt", prefix, t.wYear, t.wMonth, t.wDay,
             t.wHour, t.wMinute, t.wSecond);
}

/* Files in outbox\ are pending mail; names starting "attach" are also attached. */
static int queue_report(const char *prefix) {
    char text[4096], name[64], path[MAX_PATH];
    make_report(text, sizeof text);
    report_name(name, sizeof name, prefix);
    snprintf(path, sizeof path, "%s\\outbox\\%s", g_dir, name);
    char tmp[MAX_PATH + 8];
    snprintf(tmp, sizeof tmp, "%s.part", path);   /* the sender must not see half a file */
    return write_file(tmp, text) && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
}

static void save_report(void) {
    char docs[MAX_PATH], name[64], path[MAX_PATH + 80], text[4096];
    if (SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL, 0, docs) != S_OK) strcpy(docs, g_dir);
    make_report(text, sizeof text);
    report_name(name, sizeof name, "ram_report");
    snprintf(path, sizeof path, "%s\\%s", docs, name);
    if (write_file(path, text)) set_status("Saved %s", path);
    else set_status("Could not save %s", path);
}

static unsigned __stdcall send_thread(void *arg) {
    Config *c = arg;
    char pattern[MAX_PATH], path[MAX_PATH + 300], done[MAX_PATH + 300], subject[128], body[4096], err[160];
    WIN32_FIND_DATAA fd;
    snprintf(pattern, sizeof pattern, "%s\\outbox\\*.txt", g_dir);
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            snprintf(path, sizeof path, "%s\\outbox\\%s", g_dir, fd.cFileName);
            snprintf(done, sizeof done, "%s\\sent\\%s", g_dir, fd.cFileName);
            if (strstr(fd.cFileName, ".part")) continue;
            FILE *f = fopen(path, "r");
            if (!f) continue;
            body[fread(body, 1, sizeof body - 1, f)] = 0;
            fclose(f);
            snprintf(subject, sizeof subject, "System usage report: %s", g_specs.host);
            Mail m = {c->host, c->port, c->from, c->password, c->to, subject, body,
                      strncmp(fd.cFileName, "attach", 6) ? NULL : path, NULL};
            set_status("Sending email...");
            if (!mail_send(&m, err, sizeof err)) {
                set_status("Send failed: %s. Will retry (C = change settings)", err);
                break;
            }
            MoveFileExA(path, done, MOVEFILE_REPLACE_EXISTING);
            set_status("Email sent to %s", c->to);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    SecureZeroMemory(c, sizeof *c);
    free(c);
    InterlockedExchange(&g_sending, 0);
    return 0;
}

/* 0 if a send is already running, so the caller tries again shortly. */
static int flush_outbox(const Config *c) {
    if (InterlockedCompareExchange(&g_sending, 1, 0)) return 0;
    Config *copy = malloc(sizeof *copy);
    if (copy) {
        *copy = *c;
        HANDLE t = (HANDLE)_beginthreadex(NULL, 0, send_thread, copy, 0, NULL);
        if (t) { CloseHandle(t); return 1; }
        free(copy);
    }
    InterlockedExchange(&g_sending, 0);
    return 1;
}

/* ---------- screen ---------- */
static char g_frame[16384];
static size_t g_len;

static void put(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    int n = vsnprintf(g_frame + g_len, sizeof g_frame - g_len, fmt, a);
    va_end(a);
    if (n > 0) g_len += (size_t)n < sizeof g_frame - g_len ? (size_t)n : sizeof g_frame - g_len - 1;
}

static const char *colour(double p) { return p >= 90 ? "\x1b[91m" : p >= 70 ? "\x1b[93m" : "\x1b[94m"; }

static void bar(const char *label, double pct, const char *note) {
    int fill = (int)(pct * 40 / 100 + 0.5);
    put(" %-7s %s", label, colour(pct));
    for (int i = 0; i < 40; i++) put(i < fill ? "\xe2\x96\x88" : "\xe2\x96\x91");
    put("\x1b[0m %5.1f%%  %s\x1b[K\n", pct, note);
}

static void draw(double ram, double cpu, double commit, const MEMORYSTATUSEX *m,
                 const double *hist, const Config *c) {
    char used[32], total[32], avail[32], cached[32], note[96], status[256];
    PERFORMANCE_INFORMATION pi = {.cb = sizeof pi};
    GetPerformanceInfo(&pi, sizeof pi);
    fmt_bytes(m->ullTotalPhys - m->ullAvailPhys, used, sizeof used);
    fmt_bytes(m->ullTotalPhys, total, sizeof total);
    fmt_bytes(m->ullAvailPhys, avail, sizeof avail);
    fmt_bytes((uint64_t)pi.SystemCache * pi.PageSize, cached, sizeof cached);

    g_len = 0;
    put("\x1b[H\x1b[1m RAM Monitor\x1b[0m  %s\x1b[K\n\x1b[K\n", g_specs.host);
    snprintf(note, sizeof note, "%s / %s", used, total);
    bar("RAM", ram, note);
    bar("CPU", cpu, "");
    bar("Commit", commit, "RAM + page file");
    put(" Available %s   Cached %s\x1b[K\n\x1b[K\n RAM, last 60 s\x1b[K\n", avail, cached);
    for (int row = GRAPH_ROWS; row > 0; row--) {
        put(" %3d%% \x1b[94m", row * 100 / GRAPH_ROWS);
        for (int i = 0; i < HISTORY_LEN; i++)
            put(hist[i] > (row - 1) * 100.0 / GRAPH_ROWS ? "\xe2\x96\x88" : " ");
        put("\x1b[0m\x1b[K\n");
    }
    char disks[1024];
    disk_info(disks, sizeof disks);
    put("\x1b[K\n Disks\x1b[K\n");
    for (char *line = strtok(disks, "\n"); line; line = strtok(NULL, "\n")) put("%s\x1b[K\n", line);

    int left = (int)(PERIOD_SECONDS - g_period.seconds);
    if (left < 0) left = 0;
    EnterCriticalSection(&g_lock);
    strcpy(status, g_status);
    LeaveCriticalSection(&g_lock);
    put("\x1b[K\n Next report in %02d:%02d:%02d, to %s\x1b[K\n", left / 3600, left / 60 % 60, left % 60, c->to);
    put(" %s\x1b[K\n\x1b[K\n", status);
    put(" [S] Save  [E] Email now  [B] Save + email  [C] Settings  [Q] Quit\x1b[K\x1b[J");
    DWORD w;
    WriteFile(g_out, g_frame, (DWORD)g_len, &w, NULL);
}

static BOOL WINAPI on_close(DWORD type) {
    (void)type;
    save_state();
    return FALSE;
}

int main(void) {
    CreateMutexA(NULL, TRUE, "Local\\RamMonitorSingleton");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        puts("RAM Monitor is already running.");
        Sleep(3000);
        return 0;
    }
    InitializeCriticalSection(&g_lock);
    curl_global_init(CURL_GLOBAL_DEFAULT);

    const char *base = getenv("LOCALAPPDATA");
    snprintf(g_dir, sizeof g_dir, "%s\\RamMonitor", base ? base : ".");
    CreateDirectoryA(g_dir, NULL);
    char sub[MAX_PATH];
    path_in(sub, "outbox"); CreateDirectoryA(sub, NULL);
    path_in(sub, "sent");   CreateDirectoryA(sub, NULL);

    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    GetConsoleMode(g_out, &mode);
    SetConsoleMode(g_out, mode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    quick_edit(0);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleTitleA("RAM Monitor");

    Config cfg = {0};
    if (!load_config(&cfg)) setup(&cfg);
    load_specs();
    char state[MAX_PATH];
    path_in(state, "state.bin");
    if (!period_load(&g_period, state)) period_reset(&g_period, (int64_t)time(NULL));
    SetConsoleCtrlHandler(on_close, TRUE);
    printf("\x1b[2J\x1b[?25l");
    fflush(stdout);

    double hist[HISTORY_LEN] = {0};
    ULONGLONG last = GetTickCount64(), last_try = 0, last_save = last;
    cpu_percent();
    for (int running = 1; running;) {
        for (int i = 0; i < 10 && !_kbhit(); i++) Sleep(100);
        ULONGLONG now = GetTickCount64();

        MEMORYSTATUSEX m = {.dwLength = sizeof m};
        GlobalMemoryStatusEx(&m);
        double ram = 100.0 * (m.ullTotalPhys - m.ullAvailPhys) / m.ullTotalPhys;
        double commit = 100.0 * (m.ullTotalPageFile - m.ullAvailPageFile) / m.ullTotalPageFile;
        /* Sample once a second; key presses must not shorten the CPU interval. */
        static double cpu;
        double dt = (now - last) / 1000.0;
        if (dt >= 0.9) {
            cpu = cpu_percent();
            last = now;
            EnterCriticalSection(&g_lock);
            period_add(&g_period, dt, ram, cpu, commit);
            LeaveCriticalSection(&g_lock);
            memmove(hist, hist + 1, (HISTORY_LEN - 1) * sizeof *hist);
            hist[HISTORY_LEN - 1] = ram;
        }

        if (period_done(&g_period) && queue_report("daily")) {
            period_reset(&g_period, (int64_t)time(NULL));
            save_state();
            last_try = 0;
        }
        if (now - last_save >= 30000) { save_state(); last_save = now; }
        if (!last_try || now - last_try >= RETRY_MS) { if (flush_outbox(&cfg)) last_try = now; }

        while (_kbhit()) {
            int k = _getch();
            if (k == 0 || k == 0xE0) { _getch(); continue; }
            switch (k | 32) {
            case 's': save_report(); break;
            case 'e': case 'b':
                if ((k | 32) == 'b') save_report();
                if (queue_report((k | 32) == 'b' ? "attach" : "now")) { set_status("Email queued"); last_try = 0; }
                else set_status("Could not create the report");
                break;
            case 'c':
                if (g_sending) set_status("Wait for the current email to finish");
                else { setup(&cfg); last_try = 0; }
                break;
            case 'q': running = 0; break;
            }
        }
        draw(ram, cpu, commit, &m, hist, &cfg);
    }
    save_state();
    if (g_sending) puts("\nFinishing the email...");
    while (g_sending) Sleep(100);
    printf("\x1b[0m\x1b[?25h\n");
    curl_global_cleanup();
    return 0;
}
