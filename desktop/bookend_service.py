#!/usr/bin/env python3
"""Bookend: the background service a kid's laptop runs so that borrowing a book in Libby
(via the companion Firefox extension, see ../firefox-extension/) just sends it straight
to their Kobo -- no file picker, no typing an IP address, no Adobe ID to enter.

Start this once and leave it running (see the project README for making it start
automatically at login). It listens only on 127.0.0.1:8765 -- nothing outside this
laptop can reach it -- for the extension to POST a loan ticket's raw bytes to.
"""
import glob
import os
import subprocess
import sys
import tempfile
import threading
import tkinter as tk
import xml.etree.ElementTree as ET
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
        # Bookend deliberately never strips real copy protection (see koadept_fulfill's
        # "still copy-protected" case in adept_shim.cpp) -- some library loans are
        # genuinely DRM-encrypted and this is expected, not a bug, so it gets its own
        # kid-friendly message instead of the generic "ask a grown-up" one.
        if "copy-protected" in str(e):
            set_status("This book can't be used.")
            notify("Bookend", "This book has extra copy protection Bookend can't handle. Try a different book!")
        else:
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


def describe_ticket(path):
    """A friendly "Title by Author" label for an .acsm file, falling back to its
    filename if it doesn't parse as one (so a bad file still shows up, just plainly)."""
    try:
        ns = {"dc": "http://purl.org/dc/elements/1.1/"}
        root_el = ET.parse(path).getroot()
        title = root_el.findtext(".//dc:title", namespaces=ns)
        creator = root_el.findtext(".//dc:creator", namespaces=ns)
        if title:
            return f"{title} by {creator}" if creator else title
    except ET.ParseError:
        pass
    return os.path.basename(path)


def open_file_from_disk(path):
    with open(path, "rb") as f:
        data = f.read()
    threading.Thread(target=handle_acsm_bytes, args=(data,), daemon=True).start()


def browse_other_file():
    downloads_dir = os.path.join(os.path.expanduser("~"), "Downloads")
    path = filedialog.askopenfilename(
        filetypes=[("Loan ticket", "*.acsm"), ("All files", "*.*")],
        initialdir=downloads_dir if os.path.isdir(downloads_dir) else os.path.expanduser("~"),
    )
    if path:
        open_file_from_disk(path)


def pick_file_manually():
    # A plain OS file-open dialog can't reliably be made bigger from Tkinter, which is
    # exactly what felt too small here -- so for the common case (a ticket just
    # downloaded into Downloads) this shows our own big, fully-resizable list of
    # book titles instead. "Browse for another file..." below still falls back to the
    # OS dialog for a ticket saved somewhere else.
    downloads_dir = os.path.join(os.path.expanduser("~"), "Downloads")
    tickets = sorted(glob.glob(os.path.join(downloads_dir, "*.acsm")), key=os.path.getmtime, reverse=True)

    win = tk.Toplevel(root)
    win.title("Choose a book")
    win.geometry("640x480")
    win.minsize(480, 360)

    frm = ttk.Frame(win, padding=24)
    frm.pack(fill="both", expand=True)

    ttk.Label(frm, text="Choose a book", font=("", 20, "bold")).pack(anchor="w", pady=(0, 16))

    if tickets:
        list_frame = ttk.Frame(frm)
        list_frame.pack(fill="both", expand=True)

        listbox = tk.Listbox(list_frame, font=("", 14), activestyle="none", height=8)
        scrollbar = ttk.Scrollbar(list_frame, orient="vertical", command=listbox.yview)
        listbox.configure(yscrollcommand=scrollbar.set)
        listbox.pack(side="left", fill="both", expand=True)
        scrollbar.pack(side="right", fill="y")

        for path in tickets:
            listbox.insert("end", describe_ticket(path))

        def open_selected():
            selection = listbox.curselection()
            if selection:
                open_file_from_disk(tickets[selection[0]])
                win.destroy()

        listbox.bind("<Double-Button-1>", lambda _e: open_selected())

        ttk.Button(frm, text="Open", command=open_selected, style="Big.TButton") \
            .pack(anchor="e", pady=(16, 0), ipadx=12, ipady=6)
    else:
        ttk.Label(frm, text="No book tickets found in Downloads.", font=("", 14)).pack(anchor="w")

    ttk.Button(frm, text="Browse for another file...", command=browse_other_file) \
        .pack(anchor="w", pady=(16, 0))


def main():
    global root, status_var

    threading.Thread(target=run_server, daemon=True).start()

    root = tk.Tk()
    root.title("Bookend")
    root.geometry("720x480")
    root.minsize(560, 380)

    style = ttk.Style()
    style.configure("Big.TButton", font=("", 14))

    frm = ttk.Frame(root, padding=32)
    frm.pack(fill="both", expand=True)

    ttk.Label(frm, text="\U0001F4DA", font=("", 48)).pack(anchor="center", pady=(0, 8))
    ttk.Label(frm, text="Bookend is running!", font=("", 26, "bold")).pack(anchor="center")
    ttk.Label(frm, text="Borrow a book in Libby and it will show up\non your Kobo all by itself.",
              font=("", 16), justify="center").pack(anchor="center", pady=(10, 28))

    status_var = tk.StringVar(value="Waiting for a book...")
    ttk.Label(frm, textvariable=status_var, font=("", 15), foreground="#555",
              wraplength=620, justify="center").pack(anchor="center", fill="x")

    ttk.Button(frm, text="Add a book file by hand...", command=pick_file_manually, style="Big.TButton") \
        .pack(anchor="center", pady=(32, 0), ipadx=12, ipady=8)

    root.mainloop()


if __name__ == "__main__":
    main()
