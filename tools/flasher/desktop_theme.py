"""Modern shared styling for Horizon Service Center desktop tools."""
from tkinter import ttk

BG = "#0d141a"
PANEL = "#18222b"
FIELD = "#10171d"
TEXT = "#e7edf3"
MUTED = "#8d9baa"
ACCENT = "#2b8c83"


def apply_dark(root):
    """Apply a calm graphite/teal palette instead of the legacy Matrix-green skin."""
    from tkinter import font as tkfont

    root.configure(background=BG)
    family = "Segoe UI" if "Segoe UI" in tkfont.families(root) else "DejaVu Sans"
    for name in ("TkDefaultFont", "TkTextFont", "TkFixedFont", "TkMenuFont",
                 "TkHeadingFont", "TkCaptionFont", "TkSmallCaptionFont", "TkIconFont",
                 "TkTooltipFont"):
        tkfont.nametofont(name, root=root).configure(family=family, size=10)
    root.option_add("*Font", (family, 10))
    style = ttk.Style(root)
    style.theme_use("clam")
    style.configure(".", font=(family, 10), background=BG, foreground=TEXT,
                    fieldbackground=FIELD, bordercolor="#2a3943",
                    lightcolor=PANEL, darkcolor=BG, troughcolor=FIELD,
                    selectbackground="#285b56", selectforeground="#ffffff")
    style.configure("TFrame", background=BG)
    style.configure("TLabel", background=BG, foreground=TEXT)
    style.configure("TButton", background=PANEL, foreground=TEXT,
                    padding=(10, 7), relief="flat", borderwidth=0)
    style.map("TButton", background=[("active", "#263640"), ("disabled", "#18222b")],
              foreground=[("disabled", "#687985")])
    style.configure("TEntry", fieldbackground=FIELD, foreground=TEXT,
                    insertcolor=TEXT, padding=7)
    style.configure("TCombobox", fieldbackground=FIELD, foreground=TEXT,
                    padding=7, arrowcolor=TEXT)
    style.map("TCombobox", fieldbackground=[("readonly", FIELD)],
              foreground=[("readonly", TEXT)], selectbackground=[("readonly", "#285b56")])
    style.configure("TCheckbutton", background=PANEL, foreground=TEXT, padding=4)
    style.map("TCheckbutton", background=[("active", PANEL)],
              foreground=[("disabled", "#687985")])
    style.configure("TNotebook", background=BG, borderwidth=0, tabmargins=(0, 0, 0, 0))
    style.configure("TNotebook.Tab", background=PANEL, foreground=TEXT, padding=(12, 8))
    style.map("TNotebook.Tab",
              background=[("selected", "#234640"), ("active", "#263640")],
              foreground=[("disabled", MUTED), ("selected", "#a9f0e2")])
    style.configure("TProgressbar", background="#42b8a8", troughcolor="#26343d")
    for widget in ("Text", "Listbox", "Entry", "Spinbox"):
        root.option_add(f"*{widget}.background", FIELD)
        root.option_add(f"*{widget}.foreground", TEXT)
        root.option_add(f"*{widget}.selectBackground", "#285b56")
        root.option_add(f"*{widget}.selectForeground", "#ffffff")
        root.option_add(f"*{widget}.insertBackground", TEXT)
    root.option_add("*Toplevel.background", BG)
    root.option_add("*TCombobox*Listbox.background", FIELD)
    root.option_add("*TCombobox*Listbox.foreground", TEXT)
    root.option_add("*TCombobox*Listbox.selectBackground", "#285b56")
    return style
