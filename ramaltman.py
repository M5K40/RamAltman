"""
RAM Monitor - Live system memory dashboard
Requires: pip install psutil
Run:      python ram_monitor.py
"""

import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog
import psutil
import time
import smtplib
import ssl
import os
import platform
from email.mime.multipart import MIMEMultipart
from email.mime.text      import MIMEText
from email.mime.base      import MIMEBase
from email                import encoders
from collections          import deque

# ── Config ───────────────────────────────────────────────────────────────────
REFRESH_MS   = 1000
HISTORY_LEN  = 60
BAR_W, BAR_H = 480, 22
CANVAS_W     = 480
CANVAS_H     = 80

# ── Palette ──────────────────────────────────────────────────────────────────
BG     = "#0d1117"
PANEL  = "#161b22"
BORDER = "#21262d"
TEXT   = "#e6edf3"
DIM    = "#7d8590"
ACCENT = "#58a6ff"
WARN   = "#d29922"
CRIT   = "#f85149"
GREEN  = "#3fb950"

BTN_BG     = "#21262d"
BTN_HOVER  = "#30363d"
BTN_ACTIVE = "#388bfd"


def usage_color(pct: float) -> str:
    if pct >= 90: return CRIT
    if pct >= 70: return WARN
    return ACCENT


def fmt_bytes(n: int) -> str:
    for unit in ("B", "KB", "MB", "GB", "TB"):
        if n < 1024:
            return f"{n:.1f} {unit}"
        n /= 1024
    return f"{n:.1f} PB"


def build_report(vm, swap, history) -> str:
    """Return a plain-text RAM report string."""
    now    = time.strftime("%Y-%m-%d %H:%M:%S")
    pct    = vm.percent
    cached = getattr(vm, "cached", getattr(vm, "buffers", 0))
    sw_pct = swap.percent

    if pct >= 90:   status = "CRITICAL"
    elif pct >= 70: status = "WARNING"
    else:           status = "HEALTHY"

    pts = list(history)
    avg = sum(pts) / len(pts) if pts else 0
    peak = max(pts) if pts else 0

    lines = [
        "=" * 52,
        "  RAM MONITOR REPORT",
        f"  Generated : {now}",
        f"  Host      : {platform.node()}",
        f"  OS        : {platform.system()} {platform.release()}",
        "=" * 52,
        "",
        f"  Status    : {status}",
        f"  Usage     : {pct:.1f}%",
        f"  Total     : {fmt_bytes(vm.total)}",
        f"  Used      : {fmt_bytes(vm.used)}",
        f"  Available : {fmt_bytes(vm.available)}",
        f"  Cached    : {fmt_bytes(cached)}",
        "",
        "  ── Swap ──────────────────────────────────",
        f"  Swap Used : {fmt_bytes(swap.used)} / {fmt_bytes(swap.total)} ({sw_pct:.1f}%)",
        "",
        "  ── 60-second History ─────────────────────",
        f"  Average   : {avg:.1f}%",
        f"  Peak      : {peak:.1f}%",
        "  Samples   : " + "  ".join(f"{v:.0f}%" for v in pts[-10:]) + "  (last 10)",
        "",
        "=" * 52,
    ]
    return "\n".join(lines)


# ── Email dialog ─────────────────────────────────────────────────────────────
class EmailDialog(tk.Toplevel):
    """Modal dialog to collect SMTP credentials and send the report."""

    def __init__(self, parent, report_text: str, attachment_path: str | None = None):
        super().__init__(parent)
        self.report_text     = report_text
        self.attachment_path = attachment_path
        self.title("Send Report by Email")
        self.configure(bg=BG)
        self.resizable(False, False)
        self.grab_set()
        self._build()
        self.transient(parent)

    def _field(self, parent, label: str, default: str = "", show: str = "") -> tk.Entry:
        row = tk.Frame(parent, bg=BG)
        row.pack(fill="x", pady=(0, 8))
        tk.Label(row, text=label, bg=BG, fg=DIM,
                 font=("Segoe UI", 9), width=16, anchor="w").pack(side="left")
        e = tk.Entry(row, bg=PANEL, fg=TEXT, insertbackground=TEXT,
                     relief="flat", font=("Segoe UI", 9),
                     highlightthickness=1, highlightbackground=BORDER,
                     show=show)
        e.insert(0, default)
        e.pack(side="left", fill="x", expand=True, ipady=4, ipadx=4)
        return e

    def _build(self):
        pad = dict(padx=20, pady=10)

        tk.Label(self, text="Email Settings", bg=BG, fg=TEXT,
                 font=("Segoe UI", 12, "bold")).pack(anchor="w", **pad)
        tk.Frame(self, bg=BORDER, height=1).pack(fill="x", padx=20)

        body = tk.Frame(self, bg=BG)
        body.pack(fill="x", padx=20, pady=12)

        self.e_smtp   = self._field(body, "SMTP server",   "smtp.gmail.com")
        self.e_port   = self._field(body, "Port",          "465")
        self.e_from   = self._field(body, "From address")
        self.e_pass   = self._field(body, "Password / token", show="•")
        self.e_to     = self._field(body, "To (comma-sep)")
        self.e_subj   = self._field(body, "Subject",
                                    f"RAM Report – {time.strftime('%Y-%m-%d %H:%M')}")

        # attach checkbox
        self.attach_var = tk.BooleanVar(value=bool(self.attachment_path))
        chk_row = tk.Frame(body, bg=BG)
        chk_row.pack(fill="x", pady=(0, 8))
        tk.Checkbutton(chk_row, text="Attach .txt file",
                       variable=self.attach_var,
                       bg=BG, fg=DIM, selectcolor=PANEL,
                       activebackground=BG, activeforeground=TEXT,
                       font=("Segoe UI", 9),
                       state="normal" if self.attachment_path else "disabled"
                       ).pack(side="left")

        # note
        tk.Label(body,
                 text="Tip: Gmail users — use an App Password, not your\n"
                      "account password (myaccount.google.com → Security → App passwords).",
                 bg=BG, fg=DIM, font=("Segoe UI", 8), justify="left"
                 ).pack(anchor="w", pady=(0, 4))

        tk.Frame(self, bg=BORDER, height=1).pack(fill="x", padx=20)

        btn_row = tk.Frame(self, bg=BG)
        btn_row.pack(fill="x", padx=20, pady=12)

        self._btn(btn_row, "Cancel",    self.destroy,  BTN_BG).pack(side="right", padx=(8, 0))
        self._btn(btn_row, "Send →",    self._send,    BTN_ACTIVE).pack(side="right")

        self.lbl_status = tk.Label(self, text="", bg=BG, fg=DIM,
                                   font=("Segoe UI", 9))
        self.lbl_status.pack(pady=(0, 10))

    def _btn(self, parent, text, cmd, bg):
        b = tk.Label(parent, text=text, bg=bg, fg=TEXT,
                     font=("Segoe UI", 9), padx=12, pady=6, cursor="hand2")
        b.bind("<Button-1>", lambda _: cmd())
        return b

    def _send(self):
        smtp_host = self.e_smtp.get().strip()
        port      = int(self.e_port.get().strip() or 465)
        sender    = self.e_from.get().strip()
        password  = self.e_pass.get()
        recipients= [r.strip() for r in self.e_to.get().split(",") if r.strip()]
        subject   = self.e_subj.get().strip()

        if not all([smtp_host, sender, password, recipients]):
            messagebox.showerror("Missing fields",
                                 "Please fill in SMTP server, From, Password, and To.",
                                 parent=self)
            return

        self.lbl_status.configure(text="Connecting…", fg=DIM)
        self.update()

        try:
            msg = MIMEMultipart()
            msg["From"]    = sender
            msg["To"]      = ", ".join(recipients)
            msg["Subject"] = subject
            msg.attach(MIMEText(self.report_text, "plain"))

            if self.attach_var.get() and self.attachment_path and \
               os.path.exists(self.attachment_path):
                with open(self.attachment_path, "rb") as f:
                    part = MIMEBase("application", "octet-stream")
                    part.set_payload(f.read())
                encoders.encode_base64(part)
                part.add_header("Content-Disposition",
                                f'attachment; filename="{os.path.basename(self.attachment_path)}"')
                msg.attach(part)

            ctx = ssl.create_default_context()
            with smtplib.SMTP_SSL(smtp_host, port, context=ctx) as server:
                server.login(sender, password)
                server.sendmail(sender, recipients, msg.as_string())

            self.lbl_status.configure(text="✓ Email sent!", fg=GREEN)
            self.after(1500, self.destroy)

        except Exception as exc:
            self.lbl_status.configure(text="", fg=DIM)
            messagebox.showerror("Send failed", str(exc), parent=self)


# ── Main window ───────────────────────────────────────────────────────────────
class RamMonitor(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("RAM Monitor")
        self.configure(bg=BG)
        self.resizable(False, False)

        self.history: deque[float] = deque([0.0] * HISTORY_LEN, maxlen=HISTORY_LEN)
        self._running = True
        self._last_vm   = None
        self._last_swap = None

        self._build_ui()
        self._refresh()
        self.protocol("WM_DELETE_WINDOW", self._quit)

    # ── Button factory ───────────────────────────────────────────────────────
    def _make_btn(self, parent, text: str, cmd, icon: str = "") -> tk.Label:
        label = f"{icon}  {text}" if icon else text
        b = tk.Label(parent, text=label, bg=BTN_BG, fg=TEXT,
                     font=("Segoe UI", 9), padx=10, pady=5,
                     cursor="hand2",
                     highlightthickness=1, highlightbackground=BORDER)
        b.bind("<Button-1>",   lambda _: cmd())
        b.bind("<Enter>",      lambda _: b.configure(bg=BTN_HOVER))
        b.bind("<Leave>",      lambda _: b.configure(bg=BTN_BG))
        b.bind("<ButtonRelease-1>", lambda _: b.configure(bg=BTN_HOVER))
        return b

    # ── UI construction ──────────────────────────────────────────────────────
    def _build_ui(self):
        # ── Header ────────────────────────────────────────────────────────
        hdr = tk.Frame(self, bg=BG)
        hdr.pack(fill="x", padx=20, pady=(18, 0))

        tk.Label(hdr, text="RAM Monitor", bg=BG, fg=TEXT,
                 font=("Segoe UI", 15, "bold")).pack(side="left")

        self.lbl_time = tk.Label(hdr, text="", bg=BG, fg=DIM,
                                 font=("Segoe UI", 9))
        self.lbl_time.pack(side="right", pady=4)

        tk.Frame(self, bg=BORDER, height=1).pack(fill="x", padx=20, pady=(10, 0))

        # ── Big percentage ────────────────────────────────────────────────
        pct_frame = tk.Frame(self, bg=BG)
        pct_frame.pack(padx=20, pady=(14, 0))

        self.lbl_pct = tk.Label(pct_frame, text="0%", bg=BG, fg=ACCENT,
                                font=("Segoe UI", 44, "bold"))
        self.lbl_pct.pack(side="left")

        sub = tk.Frame(pct_frame, bg=BG)
        sub.pack(side="left", padx=(10, 0), pady=(12, 0))
        tk.Label(sub, text="in use", bg=BG, fg=DIM,
                 font=("Segoe UI", 10)).pack(anchor="w")
        self.lbl_avail = tk.Label(sub, text="", bg=BG, fg=TEXT,
                                  font=("Segoe UI", 10))
        self.lbl_avail.pack(anchor="w")

        # ── Usage bar ─────────────────────────────────────────────────────
        bar_frame = tk.Frame(self, bg=BG)
        bar_frame.pack(padx=20, pady=(10, 4))

        self.bar_canvas = tk.Canvas(bar_frame, width=BAR_W, height=BAR_H,
                                    bg=PANEL, highlightthickness=1,
                                    highlightbackground=BORDER)
        self.bar_canvas.pack()
        self.bar_fill = self.bar_canvas.create_rectangle(
            0, 0, 0, BAR_H, fill=ACCENT, outline="")
        for pct in (25, 50, 75):
            x = int(BAR_W * pct / 100)
            self.bar_canvas.create_line(x, 0, x, BAR_H, fill=BORDER, width=1)

        # ── Stats grid ────────────────────────────────────────────────────
        grid = tk.Frame(self, bg=BG)
        grid.pack(padx=20, pady=(4, 0))

        for col, (title, attr) in enumerate([
            ("Total",     "lbl_total"),
            ("Used",      "lbl_used"),
            ("Available", "lbl_avail2"),
            ("Cached",    "lbl_cached"),
        ]):
            cell = tk.Frame(grid, bg=PANEL, padx=12, pady=8,
                            highlightthickness=1, highlightbackground=BORDER)
            cell.grid(row=0, column=col, padx=(0, 8) if col < 3 else 0)
            tk.Label(cell, text=title, bg=PANEL, fg=DIM,
                     font=("Segoe UI", 8)).pack(anchor="w")
            lbl = tk.Label(cell, text="—", bg=PANEL, fg=TEXT,
                           font=("Segoe UI", 10, "bold"))
            lbl.pack(anchor="w")
            setattr(self, attr, lbl)

        # ── Sparkline ─────────────────────────────────────────────────────
        tk.Label(self, text="Usage — last 60 s", bg=BG, fg=DIM,
                 font=("Segoe UI", 8)).pack(anchor="w", padx=20, pady=(14, 2))

        self.spark = tk.Canvas(self, width=CANVAS_W, height=CANVAS_H,
                               bg=PANEL, highlightthickness=1,
                               highlightbackground=BORDER)
        self.spark.pack(padx=20)

        for pct in (25, 50, 75, 100):
            y = int(CANVAS_H - CANVAS_H * pct / 100)
            self.spark.create_line(0, y, CANVAS_W, y, fill=BORDER, dash=(3, 4))
            self.spark.create_text(CANVAS_W - 2, y + 2, text=f"{pct}%",
                                   fill=DIM, font=("Segoe UI", 7), anchor="ne")

        self.spark_line = self.spark.create_line(0, 0, 1, 1,
                                                 fill=ACCENT, width=1.5, smooth=True)
        self.spark_area = self.spark.create_polygon(0, 0, fill=ACCENT,
                                                    stipple="gray25", outline="")

        # ── Swap ──────────────────────────────────────────────────────────
        tk.Frame(self, bg=BORDER, height=1).pack(fill="x", padx=20, pady=(14, 0))

        swap_row = tk.Frame(self, bg=BG)
        swap_row.pack(fill="x", padx=20, pady=(10, 0))
        tk.Label(swap_row, text="Swap", bg=BG, fg=DIM,
                 font=("Segoe UI", 9, "bold")).pack(side="left")
        self.lbl_swap_pct = tk.Label(swap_row, text="0%", bg=BG, fg=DIM,
                                     font=("Segoe UI", 9))
        self.lbl_swap_pct.pack(side="right")

        self.swap_bar = tk.Canvas(self, width=BAR_W, height=10,
                                  bg=PANEL, highlightthickness=1,
                                  highlightbackground=BORDER)
        self.swap_bar.pack(padx=20, pady=(4, 0))
        self.swap_fill = self.swap_bar.create_rectangle(0, 0, 0, 10,
                                                        fill=DIM, outline="")

        # ── Status dot ────────────────────────────────────────────────────
        status_row = tk.Frame(self, bg=BG)
        status_row.pack(anchor="w", padx=20, pady=(12, 4))

        self.dot = tk.Canvas(status_row, width=10, height=10,
                             bg=BG, highlightthickness=0)
        self.dot.pack(side="left", padx=(0, 6))
        self.dot_oval = self.dot.create_oval(1, 1, 9, 9, fill=GREEN, outline="")
        self.lbl_status = tk.Label(status_row, text="Healthy", bg=BG,
                                   fg=GREEN, font=("Segoe UI", 9))
        self.lbl_status.pack(side="left")

        # ── Action buttons ────────────────────────────────────────────────
        tk.Frame(self, bg=BORDER, height=1).pack(fill="x", padx=20, pady=(10, 0))

        btn_row = tk.Frame(self, bg=BG)
        btn_row.pack(fill="x", padx=20, pady=14)

        self._make_btn(btn_row, "Save report as .txt",
                       self._save_txt, "💾").pack(side="left", padx=(0, 8))
        self._make_btn(btn_row, "Email report",
                       self._email_report, "✉").pack(side="left", padx=(0, 8))
        self._make_btn(btn_row, "Save & email",
                       self._save_and_email, "📤").pack(side="left")

    # ── Report helpers ────────────────────────────────────────────────────────
    def _get_report(self) -> str:
        vm   = self._last_vm   or psutil.virtual_memory()
        swap = self._last_swap or psutil.swap_memory()
        return build_report(vm, swap, self.history)

    def _save_txt(self, path: str | None = None) -> str | None:
        """Save report to a .txt file. Returns saved path or None on cancel."""
        if path is None:
            default = f"ram_report_{time.strftime('%Y%m%d_%H%M%S')}.txt"
            path = filedialog.asksaveasfilename(
                defaultextension=".txt",
                filetypes=[("Text files", "*.txt"), ("All files", "*.*")],
                initialfile=default,
                title="Save RAM Report",
            )
        if not path:
            return None
        try:
            with open(path, "w", encoding="utf-8") as f:
                f.write(self._get_report())
            messagebox.showinfo("Saved", f"Report saved to:\n{path}")
            return path
        except Exception as exc:
            messagebox.showerror("Save failed", str(exc))
            return None

    def _email_report(self, attachment: str | None = None):
        """Open email dialog (optionally with an attachment path)."""
        EmailDialog(self, self._get_report(), attachment_path=attachment)

    def _save_and_email(self):
        """Save to .txt first, then open email dialog with that file attached."""
        path = self._save_txt()
        if path:
            self._email_report(attachment=path)

    # ── Data + refresh loop ───────────────────────────────────────────────────
    def _refresh(self):
        if not self._running:
            return

        vm   = psutil.virtual_memory()
        swap = psutil.swap_memory()
        self._last_vm   = vm
        self._last_swap = swap

        pct = vm.percent
        self.history.append(pct)
        col = usage_color(pct)

        self.lbl_pct.configure(text=f"{pct:.1f}%", fg=col)
        self.lbl_avail.configure(text=f"{fmt_bytes(vm.available)} free")

        fill_w = int(BAR_W * pct / 100)
        self.bar_canvas.coords(self.bar_fill, 0, 0, fill_w, BAR_H)
        self.bar_canvas.itemconfigure(self.bar_fill, fill=col)

        self.lbl_total.configure(text=fmt_bytes(vm.total))
        self.lbl_used.configure(text=fmt_bytes(vm.used))
        self.lbl_avail2.configure(text=fmt_bytes(vm.available))
        cached = getattr(vm, "cached", getattr(vm, "buffers", 0))
        self.lbl_cached.configure(text=fmt_bytes(cached))

        self._draw_sparkline(col)

        sw_pct = swap.percent
        self.swap_bar.coords(self.swap_fill, 0, 0, int(BAR_W * sw_pct / 100), 10)
        self.lbl_swap_pct.configure(
            text=f"{sw_pct:.1f}%  ({fmt_bytes(swap.used)} / {fmt_bytes(swap.total)})")

        if pct >= 90:   status, scol = "Critical — high memory pressure!", CRIT
        elif pct >= 70: status, scol = "Warning — usage is elevated",      WARN
        else:           status, scol = "Healthy",                           GREEN

        self.dot.itemconfigure(self.dot_oval, fill=scol)
        self.lbl_status.configure(text=status, fg=scol)
        self.lbl_time.configure(text=time.strftime("%H:%M:%S"))

        self.after(REFRESH_MS, self._refresh)

    def _draw_sparkline(self, line_col: str):
        pts  = list(self.history)
        n    = len(pts)
        step = CANVAS_W / max(n - 1, 1)

        coords_line = []
        for i, v in enumerate(pts):
            coords_line.extend([i * step, CANVAS_H - (v / 100) * CANVAS_H])

        coords_area = list(coords_line) + [(n - 1) * step, CANVAS_H, 0, CANVAS_H]

        if len(coords_line) >= 4:
            self.spark.coords(self.spark_line, *coords_line)
            self.spark.coords(self.spark_area, *coords_area)
            self.spark.itemconfigure(self.spark_line, fill=line_col)
            self.spark.itemconfigure(self.spark_area, fill=line_col)

    def _quit(self):
        self._running = False
        self.destroy()


if __name__ == "__main__":
    app = RamMonitor()
    app.mainloop()