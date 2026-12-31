#!/usr/bin/env python3
"""Bookend: the background service a kid's laptop runs so that borrowing a book in Libby
(via the companion Firefox extension, see ../firefox-extension/) just sends it straight
to their Kobo -- no file picker, no typing an IP address, no Adobe ID to enter.

Start this once and leave it running (see the project README for making it start
automatically at login). It listens only on 127.0.0.1:8765 -- nothing outside this
laptop can reach it -- for the extension to POST a loan ticket's raw bytes to.
"""
import os
import subprocess
import sys
import tempfile
import threading
import tkinter as tk
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from tkinter import filedialog, ttk

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bookend_core  # noqa: E402
import credentials  # noqa: E402

PORT = 8765

root = None
status_var = None


def notify(title, message):
    try:
        subprocess.run(["notify-send", title, message], check=False, timeout=5)
    except FileNotFoundError:
        pass  # no notify-send on this system; the status window still shows it


def set_status(text):
    if root and status_var:
        root.after(0, lambda: status_var.set(text))


def handle_acsm_bytes(data):
    set_status("Got a book! Fulfilling...")
    tmp_dir = tempfile.mkdtemp(prefix="bookend-")
    acsm_path = os.path.join(tmp_dir, "ticket.acsm")
    out_path = os.path.join(tmp_dir, "book.epub")
    with open(acsm_path, "wb") as f:
        f.write(data)

    try:
        creds = credentials.load_credentials()
        bookend_core.fulfill_acsm(acsm_path, out_path, credentials=creds, log=set_status)

        set_status("Finding your Kobo...")
        host = bookend_core.find_kobo(log=set_status)
        if not host:
            set_status("Couldn't find your Kobo.")
            notify("Bookend", "Couldn't find your Kobo. Make sure it's on and connected to WiFi.")
            return

        set_status("Sending to your Kobo...")
        bookend_core.localsend_send(host, out_path)

        set_status("Sent! Check your Kobo.")
        notify("Bookend", "Sent your book to your Kobo! \U0001F4DA")
    except Exception as e:
        set_status("Something went wrong.")
        notify("Bookend", f"Couldn't send the book -- ask a grown-up to check Bookend. ({e})")


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass  # quiet; the status window and notifications are the real UI

    def do_POST(self):
        if self.path != "/fulfill":
            self.send_response(404)
            self.end_headers()
            return
        length = int(self.headers.get("Content-Length", 0))
        data = self.rfile.read(length) if length else b""
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(b'{"ok": true}')
        threading.Thread(target=handle_acsm_bytes, args=(data,), daemon=True).start()


def run_server():
    ThreadingHTTPServer(("127.0.0.1", PORT), Handler).serve_forever()


def pick_file_manually():
    downloads_dir = os.path.join(os.path.expanduser("~"), "Downloads")
    path = filedialog.askopenfilename(
        filetypes=[("Loan ticket", "*.acsm"), ("All files", "*.*")],
        initialdir=downloads_dir if os.path.isdir(downloads_dir) else os.path.expanduser("~"),
    )
    if not path:
        return
    with open(path, "rb") as f:
        data = f.read()
    threading.Thread(target=handle_acsm_bytes, args=(data,), daemon=True).start()


def main():
    global root, status_var

    threading.Thread(target=run_server, daemon=True).start()

    root = tk.Tk()
    root.title("Bookend")
    root.geometry("420x220")
    root.minsize(320, 160)

    frm = ttk.Frame(root, padding=16)
    frm.pack(fill="both", expand=True)

    ttk.Label(frm, text="Bookend is running.", font=("", 12, "bold")).pack(anchor="w")
    ttk.Label(frm, text="Borrow a book in Libby and it will show up on your Kobo automatically.",
              justify="left", wraplength=380).pack(anchor="w", pady=(4, 12))

    status_var = tk.StringVar(value="Waiting for a book...")
    ttk.Label(frm, textvariable=status_var, foreground="#555", wraplength=380).pack(anchor="w", fill="x")

    ttk.Button(frm, text="Add a book file by hand...", command=pick_file_manually).pack(anchor="w", pady=(12, 0))

    root.mainloop()


if __name__ == "__main__":
    main()
