"""Shared desktop styles for the Service Center and Map Studio."""
import tkinter as tk
from tkinter import ttk

BG = "#0d141a"
PANEL = "#18222b"
FIELD = "#10171d"
TEXT = "#e7edf3"
MUTED = "#8d9baa"
ACCENT = "#2b8c83"
EDGE = "#364854"
TEAL = "#8dded1"


def apply_dark(root):
    from tkinter import font as tkfont

    root.configure(background=BG)
    family = "Segoe UI" if "Segoe UI" in tkfont.families(root) else "DejaVu Sans"
    for name in ("TkDefaultFont", "TkTextFont", "TkMenuFont", "TkHeadingFont",
                 "TkCaptionFont", "TkSmallCaptionFont", "TkIconFont", "TkTooltipFont"):
        tkfont.nametofont(name, root=root).configure(family=family, size=10)
    # A global *Font option overrides named ttk label fonts on Windows.
    style = ttk.Style(root)
    style.theme_use("clam")
    style.configure(".", font=(family, 10), background=PANEL, foreground=TEXT,
                    fieldbackground=FIELD, bordercolor=EDGE, lightcolor=PANEL,
                    darkcolor=PANEL, troughcolor=FIELD, selectbackground="#285b56",
                    selectforeground="#ffffff")
    style.configure("Workspace.TFrame", background=BG)
    style.configure("Card.TFrame", background=PANEL)
    style.configure("Title.TLabel", background=BG, font=(family, 18, "bold"))
    style.configure("Subtitle.TLabel", background=BG, foreground=MUTED)
    style.configure("Section.TLabel", font=(family, 10, "bold"), foreground=TEAL)
    style.configure("Muted.TLabel", foreground=MUTED)
    style.configure("TButton", padding=(12, 6), width=-8, relief="flat", borderwidth=1)
    for name, normal, hover, pressed, fg in [
        ("TButton", "#2a3c49", "#354f5e", "#20313c", TEXT),
        ("Primary.TButton", "#167b72", ACCENT, "#11655e", "#ffffff"),
        ("Nav.TButton", "#111920", "#20313c", "#25463f", "#bdcdd8"),
        ("NavActive.TButton", "#204640", "#28564f", "#234b46", TEAL),
    ]:
        style.configure(name, background=normal, foreground=fg,
                        bordercolor=normal, lightcolor=normal, darkcolor=normal)
        states = [("disabled", "#22313b"), ("pressed", pressed), ("active", hover)]
        style.map(name, background=states, lightcolor=states, darkcolor=states,
                  bordercolor=[("focus", TEAL), *states],
                  foreground=[("disabled", "#8fa2b0")])
    style.configure("Primary.TButton", font=(family, 10, "bold"), padding=(16, 6))
    for name in ("Nav.TButton", "NavActive.TButton"):
        style.configure(name, anchor="w", padding=(14, 11))
    style.configure("TMenubutton", background="#2a3c49", arrowcolor=TEXT,
                    relief="flat", padding=(10, 7))
    style.map("TMenubutton", background=[("active", "#354f5e")])
    for name in ("TEntry", "TCombobox"):
        style.configure(name, fieldbackground=FIELD, lightcolor=FIELD, darkcolor=FIELD,
                        background=FIELD, insertcolor=TEXT, padding=(8, 7), arrowcolor=TEXT)
        style.map(name, fieldbackground=[("disabled", "#152029"), ("readonly", FIELD)],
                  foreground=[("disabled", MUTED), ("readonly", TEXT)],
                  bordercolor=[("focus", TEAL), ("active", "#5d7887")],
                  selectbackground=[("readonly", "#285b56")])
    style.configure("TCheckbutton", padding=(0, 4), indicatorbackground=FIELD)
    style.map("TCheckbutton", background=[("active", PANEL)],
              indicatorbackground=[("selected", TEAL), ("active", "#354f5e")],
              foreground=[("disabled", MUTED)])
    style.layout("Icon.TRadiobutton", [
        ("Radiobutton.padding", {"sticky": "nswe", "children": [
            ("Radiobutton.focus", {"sticky": "", "children": [
                ("Radiobutton.indicator", {"side": "left", "sticky": ""}),
                ("Radiobutton.label", {"side": "left", "sticky": ""}),
            ]}),
        ]}),
    ])
    style.configure("Icon.TRadiobutton", padding=(3, 5),
                    font=(family, 9), background=FIELD, indicatorbackground=FIELD)
    style.map("Icon.TRadiobutton", foreground=[("selected", "#c4fff3")],
              background=[("selected", "#22544d"), ("active", "#314856")],
              indicatorbackground=[("selected", TEAL), ("active", "#354f5e")])
    style.configure("TLabelframe.Label", font=(family, 10, "bold"), foreground=TEAL)
    style.configure("TNotebook", borderwidth=0, tabmargins=(0, 0, 0, 0))
    style.configure("TNotebook.Tab", background="#21313d", foreground=MUTED,
                    bordercolor=PANEL, lightcolor="#21313d", darkcolor="#21313d",
                    padding=(9, 9), font=(family, 9))
    style.configure("Compact.TNotebook.Tab", padding=(3, 9))
    style.map("Compact.TNotebook.Tab", padding=[("selected", (3, 9))])
    style.map("TNotebook.Tab", expand=[("selected", (0, 0, 0, 0))],
              padding=[("selected", (9, 9))],
              background=[("selected", "#22544d"), ("active", "#314856")],
              lightcolor=[("selected", "#22544d")], darkcolor=[("selected", "#22544d")],
              foreground=[("selected", "#c4fff3"), ("active", TEXT)])
    style.configure("Horizontal.TProgressbar", thickness=7, background="#42b8a8",
                    troughcolor="#293944", bordercolor="#293944",
                    lightcolor="#42b8a8", darkcolor="#42b8a8")
    style.configure("TScrollbar", background=EDGE, troughcolor=FIELD,
                    bordercolor=FIELD, arrowcolor=MUTED, arrowsize=13)
    style.map("TScrollbar", background=[("pressed", ACCENT), ("active", "#516878")])
    for widget in ("Text", "Listbox", "Entry", "Spinbox"):
        for key, color in (("background", FIELD), ("foreground", TEXT), ("selectBackground", "#285b56"),
                           ("selectForeground", "#ffffff"), ("insertBackground", TEXT),
                           ("highlightBackground", EDGE), ("highlightColor", TEAL)):
            root.option_add(f"*{widget}.{key}", color)
        root.option_add(f"*{widget}.relief", "flat")
        root.option_add(f"*{widget}.borderWidth", 0)
    root.option_add("*Toplevel.background", BG)
    root.option_add("*TCombobox*Listbox.background", FIELD)
    root.option_add("*TCombobox*Listbox.foreground", TEXT)
    root.option_add("*TCombobox*Listbox.selectBackground", "#285b56")
    return style


def log_view(parent, **options):
    """Return a regular Text widget with a matching ttk scrollbar."""
    frame = ttk.Frame(parent)
    scroll = ttk.Scrollbar(frame)
    area = tk.Text(frame, yscrollcommand=scroll.set, highlightthickness=0, **options)
    scroll.configure(command=area.yview)
    scroll.pack(side="right", fill="y")
    area.pack(fill="both", expand=True)
    return frame, area


def scrollable(parent):
    """Keep forms accessible when their requested size exceeds the viewport."""
    # The host allocates the viewport. Hiding a scrollbar must not ask Tk
    # to shrink the whole page to its 1x1 canvas while the window grows.
    parent.grid_propagate(False)
    parent.columnconfigure(0, weight=1)
    parent.rowconfigure(0, weight=1)
    canvas = tk.Canvas(parent, highlightthickness=0, width=1, height=1, background=BG)
    canvas.grid(row=0, column=0, sticky="nsew")
    # A geometry-propagating frame tracks changes even if a tab is added
    # after first paint. Explicit canvas window sizes freeze requested widths.
    holder = ttk.Frame(canvas, style="Workspace.TFrame")
    canvas.create_window(0, 0, anchor="nw", window=holder)
    inner = ttk.Frame(holder, style="Workspace.TFrame")
    inner.grid(row=0, column=0, sticky="nsew")
    vertical = ttk.Scrollbar(parent, orient="vertical", command=canvas.yview)
    horizontal = ttk.Scrollbar(parent, orient="horizontal", command=canvas.xview)
    canvas.configure(yscrollcommand=vertical.set, xscrollcommand=horizontal.set)

    def resize(_event):
        width, height = canvas.winfo_width(), canvas.winfo_height()
        if width < 32 or height < 32:
            return
        holder.columnconfigure(0, minsize=width)
        holder.rowconfigure(0, minsize=height)
        region()

    def region(_event=None):
        needed_w, needed_h = inner.winfo_reqwidth(), inner.winfo_reqheight()
        width, height = canvas.winfo_width(), canvas.winfo_height()
        if width < 32 or height < 32:
            return
        canvas.configure(scrollregion=(0, 0, max(width, needed_w), max(height, needed_h)))
        if needed_h > height:
            vertical.grid(row=0, column=1, sticky="ns")
        else:
            vertical.grid_remove()
        if needed_w > width:
            horizontal.grid(row=1, column=0, sticky="ew")
        else:
            horizontal.grid_remove()

    canvas.bind("<Configure>", resize)
    canvas.bind("<Map>", resize)
    holder.bind("<Configure>", region)

    def wheel(event):
        if not isinstance(event.widget, tk.Widget) or not str(event.widget).startswith(str(inner) + "."):
            return
        if not vertical.winfo_ismapped():
            return
        if event.widget.winfo_class() in ("Text", "Listbox", "TCombobox", "Canvas"):
            return
        canvas.yview_scroll(-1 if event.delta > 0 else 1, "units")
        return "break"

    def reveal(event):
        widget = event.widget
        if not isinstance(widget, tk.Widget) or not str(widget).startswith(str(inner) + "."):
            return
        for axis, size, origin, move in (
            (horizontal, "winfo_width", "winfo_rootx", canvas.xview_moveto),
            (vertical, "winfo_height", "winfo_rooty", canvas.yview_moveto),
        ):
            if not axis.winfo_ismapped():
                continue
            start = getattr(widget, origin)() - getattr(inner, origin)()
            extent, total = getattr(canvas, size)(), getattr(inner, size)()
            end = start + getattr(widget, size)()
            visible = axis.get()[0] * total
            if start < visible:
                move(max(0, start - 4) / total)
            elif end > visible + extent:
                move((end - extent + 4) / total)

    root = parent.winfo_toplevel()
    root.bind("<MouseWheel>", wheel, add="+")
    root.bind("<FocusIn>", reveal, add="+")
    return inner
