"""Shared dark styling for the two independent Tk desktop applications."""
from tkinter import ttk

BG = "#0d0d0d"
PANEL = "#111a13"
FIELD = "#080c09"
TEXT = "#00ff41"
MUTED = "#76b986"
ACCENT = "#123d20"


def apply_dark(root):
    from tkinter import font as tkfont
    root.configure(background=BG)
    # Named fonts also cover menus and Tk's own input dialogs.
    family = "Courier New" if "Courier New" in tkfont.families(root) else "DejaVu Sans Mono"
    for name in ("TkDefaultFont", "TkTextFont", "TkFixedFont", "TkMenuFont",
                 "TkHeadingFont", "TkCaptionFont", "TkSmallCaptionFont", "TkIconFont", "TkTooltipFont"):
        tkfont.nametofont(name, root=root).configure(family=family, size=10)
    root.option_add("*Font", (family, 10))
    # Native Windows ttk themes ignore several background settings. Clam
    # supplies consistent dark fields/buttons on Windows and Linux.
    style = ttk.Style(root)
    style.theme_use("clam")
    style.configure(".", font=(family, 10), background=BG, foreground=TEXT, fieldbackground=FIELD,
                    bordercolor="#276937", lightcolor=PANEL, darkcolor=BG,
                    troughcolor=FIELD, selectbackground=ACCENT, selectforeground=TEXT)
    for name in ("TButton", "TCombobox", "TSpinbox", "TEntry"):
        style.configure(name, background=PANEL, foreground=TEXT, padding=6, relief="flat")
        style.map(name, background=[("active", ACCENT), ("disabled", PANEL)],
                  foreground=[("disabled", MUTED), ("readonly", TEXT)],
                  fieldbackground=[("readonly", FIELD), ("disabled", PANEL)],
                  selectbackground=[("!disabled", ACCENT)],
                  selectforeground=[("!disabled", TEXT)])
    style.configure("TProgressbar", background="#00ff41", troughcolor=FIELD)
    style.map("TCheckbutton", background=[("active", PANEL)],
              foreground=[("disabled", MUTED)])
    style.map("TRadiobutton", background=[("active", PANEL)])
    for widget in ("Text", "Listbox", "Entry", "Spinbox"):
        root.option_add(f"*{widget}.background", FIELD)
        root.option_add(f"*{widget}.foreground", TEXT)
        root.option_add(f"*{widget}.selectBackground", ACCENT)
        root.option_add(f"*{widget}.selectForeground", TEXT)
        root.option_add(f"*{widget}.insertBackground", TEXT)
    root.option_add("*Label.background", BG)
    root.option_add("*Label.foreground", TEXT)
    root.option_add("*Toplevel.background", BG)
    root.option_add("*TCombobox*Listbox.background", FIELD)
    root.option_add("*TCombobox*Listbox.foreground", TEXT)
    root.option_add("*TCombobox*Listbox.selectBackground", ACCENT)
    return style
