# SPDX-License-Identifier: MIT
"""Design tokens and ttk theme for the GamePad Macro PC editor.

One source of truth for colour, type scale and the 4/8pt spacing grid.
Palette: a restrained indigo primary (focus / key actions), a warm error
accent for "key held" states, and a neutral surface stack. Applied once at
startup via ``apply_theme`` so every widget speaks the same visual language.
"""

from __future__ import annotations

import tkinter as tk
from tkinter import ttk

# --- Colour tokens ---------------------------------------------------------
BG = "#FAFAFD"               # app background
SURFACE = "#FFFFFF"          # raised surface / node fill
SURFACE_VARIANT = "#F3F2FA"  # canvas wash, disabled fill
OUTLINE = "#E3E1EC"          # separators, ttk borders
OUTLINE_STRONG = "#C9C6D8"   # control borders, node outline
TEXT = "#1C1B1F"             # primary text
TEXT_MUTED = "#625B71"       # secondary text
TEXT_SUBTLE = "#8C8899"      # disabled / tertiary text

PRIMARY = "#5752C6"          # brand / focus / selected node
PRIMARY_DARK = "#4540A8"     # pressed / hover
PRIMARY_CONTAINER = "#ECEAFF"  # tinted surface
ON_PRIMARY = "#FFFFFF"

ERROR = "#B3261E"            # error banner, checked input text
ERROR_CONTAINER = "#F9DEDC"  # checked input indicator
INFO = "#00639B"             # gap annotations
HOLD = "#8A5A00"             # hold annotations

# --- Type scale (3 levels: title / body / label) ---------------------------
FONT_TITLE = ("Segoe UI", 13, "bold")
FONT_BODY = ("Segoe UI", 10)
FONT_LABEL = ("Segoe UI", 9)
FONT_SMALL = ("Segoe UI", 8)
FONT_MONO = ("Consolas", 10)

# --- 4/8pt spacing grid ----------------------------------------------------
SPACE_1 = 4
SPACE_2 = 8
SPACE_3 = 12
SPACE_4 = 16
SPACE_6 = 24


def apply_theme(root: tk.Misc) -> ttk.Style:
    """Install the shared ttk theme. Safe to call more than once."""
    style = ttk.Style(root)
    if "clam" in style.theme_names():
        style.theme_use("clam")

    root.configure(background=BG)

    style.configure(
        ".",
        background=BG,
        foreground=TEXT,
        font=FONT_BODY,
        bordercolor=OUTLINE,
        lightcolor=SURFACE,
        darkcolor=OUTLINE_STRONG,
        troughcolor=SURFACE_VARIANT,
        focuscolor=PRIMARY,
    )

    style.configure("TFrame", background=BG)
    style.configure("TLabel", background=BG, foreground=TEXT, font=FONT_BODY)
    style.configure("Muted.TLabel", foreground=TEXT_MUTED)
    style.configure("Title.TLabel", font=FONT_TITLE, foreground=TEXT)
    style.configure("Subtitle.TLabel", foreground=TEXT_MUTED, font=FONT_LABEL)

    style.configure(
        "TLabelframe",
        background=BG,
        bordercolor=OUTLINE,
        borderwidth=1,
        relief="solid",
        padding=SPACE_1,
    )
    style.configure(
        "TLabelframe.Label", background=BG, foreground=PRIMARY, font=("Segoe UI", 9, "bold")
    )

    style.configure(
        "TButton",
        background=SURFACE,
        foreground=TEXT,
        bordercolor=OUTLINE_STRONG,
        borderwidth=1,
        relief="solid",
        padding=(SPACE_3, SPACE_1),
        font=FONT_LABEL,
    )
    style.map(
        "TButton",
        background=[("pressed", PRIMARY_CONTAINER), ("active", PRIMARY_CONTAINER), ("disabled", SURFACE_VARIANT)],
        foreground=[("disabled", TEXT_SUBTLE), ("active", PRIMARY_DARK)],
        bordercolor=[("active", PRIMARY), ("focus", PRIMARY)],
    )
    style.configure(
        "Accent.TButton",
        background=PRIMARY,
        foreground=ON_PRIMARY,
        bordercolor=PRIMARY,
        relief="solid",
        padding=(SPACE_4, SPACE_1),
        font=("Segoe UI", 9, "bold"),
    )
    style.map(
        "Accent.TButton",
        background=[("pressed", PRIMARY_DARK), ("active", PRIMARY_DARK), ("disabled", OUTLINE_STRONG)],
        foreground=[("disabled", SURFACE_VARIANT)],
        bordercolor=[("active", PRIMARY_DARK)],
    )

    style.configure("TNotebook", background=BG, bordercolor=OUTLINE, tabmargins=(SPACE_1, SPACE_2, SPACE_1, 0))
    style.configure(
        "TNotebook.Tab",
        background=SURFACE_VARIANT,
        foreground=TEXT_MUTED,
        bordercolor=OUTLINE,
        padding=(SPACE_3, SPACE_1),
        font=FONT_LABEL,
    )
    style.map(
        "TNotebook.Tab",
        background=[("selected", SURFACE), ("active", PRIMARY_CONTAINER)],
        foreground=[("selected", PRIMARY), ("active", PRIMARY_DARK)],
        bordercolor=[("selected", PRIMARY)],
    )

    for name in ("TEntry", "TSpinbox", "TCombobox"):
        style.configure(
            name,
            fieldbackground=SURFACE,
            background=SURFACE,
            foreground=TEXT,
            bordercolor=OUTLINE_STRONG,
            insertcolor=PRIMARY,
            arrowcolor=TEXT_MUTED,
            padding=(SPACE_1, SPACE_1),
        )
        style.map(name, bordercolor=[("focus", PRIMARY)])

    style.configure("TCheckbutton", background=BG, foreground=TEXT, font=FONT_LABEL)
    style.map("TCheckbutton", foreground=[("disabled", TEXT_SUBTLE), ("active", PRIMARY_DARK)])

    style.configure(
        "TScrollbar",
        background=OUTLINE_STRONG,
        troughcolor=BG,
        bordercolor=BG,
        arrowcolor=TEXT_MUTED,
    )
    style.configure("TPanedwindow", background=BG)
    return style
