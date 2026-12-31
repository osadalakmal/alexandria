#!/usr/bin/env python3
"""Run this once, as the parent, to save a real Adobe ID for Bookend to sign in with.
Not needed for most libraries -- Bookend signs in anonymously by default. Only use this
if your library requires a real Adobe Account to fulfil loans. Kids using Bookend day to
day never see this dialog.
"""
import os
import sys
import tkinter as tk
from tkinter import messagebox, ttk

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import credentials  # noqa: E402


def save():
    adobe_id = id_var.get().strip()
    password = pw_var.get().strip()
    if not adobe_id or not password:
        messagebox.showerror("Bookend setup", "Enter both an email and a password.")
        return
    credentials.save_credentials(adobe_id, password)
    messagebox.showinfo("Bookend setup", "Saved. Bookend will sign in with this Adobe ID from now on.")
    root.destroy()


def clear():
    credentials.clear_credentials()
    messagebox.showinfo("Bookend setup", "Cleared. Bookend will sign in anonymously again.")
    root.destroy()


root = tk.Tk()
root.title("Bookend setup (parents only)")
root.geometry("380x200")

frm = ttk.Frame(root, padding=16)
frm.pack(fill="both", expand=True)

ttk.Label(frm, text="This is only needed if your library requires a real\nAdobe Account. Most don't.",
          justify="left").grid(row=0, column=0, columnspan=2, sticky="w", pady=(0, 12))

ttk.Label(frm, text="Adobe ID email:").grid(row=1, column=0, sticky="w", pady=4)
id_var = tk.StringVar()
ttk.Entry(frm, textvariable=id_var, width=28).grid(row=1, column=1, pady=4)

ttk.Label(frm, text="Password:").grid(row=2, column=0, sticky="w", pady=4)
pw_var = tk.StringVar()
ttk.Entry(frm, textvariable=pw_var, show="*", width=28).grid(row=2, column=1, pady=4)

btns = ttk.Frame(frm)
btns.grid(row=3, column=0, columnspan=2, pady=16)
ttk.Button(btns, text="Save", command=save).pack(side="left", padx=4)
ttk.Button(btns, text="Clear saved sign-in", command=clear).pack(side="left", padx=4)

root.mainloop()
