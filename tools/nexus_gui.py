#!/usr/bin/env python3
"""NEXUS control panel: pick a fault, run it, save the capture, decode it.

pip install pyocd     (keep nexus_swd.py and nexus_decode.py in the same folder)
"""
import datetime
import pathlib
import queue
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

import nexus_decode as nd

try:
    import nexus_swd
    from pyocd.core.helpers import ConnectHelper
except ImportError:          # offline decoding still works without pyocd
    nexus_swd = None

CAPTURE_DIR = pathlib.Path(__file__).resolve().parent / "captures"


def find_elf():
    found = sorted(pathlib.Path(__file__).resolve().parents[1].rglob("*.elf"),
                   key=lambda p: p.stat().st_mtime)
    return str(found[-1]) if found else ""


def swd_worker(commands, events):
    """Owns the pyocd session, so all probe access happens on this thread."""
    session = board = None
    watching, gen = False, 0
    while True:
        try:
            cmd, *args = commands.get(timeout=0.05)
        except queue.Empty:
            cmd = None
        try:
            if cmd == "connect":
                elf = nexus_swd.Elf(args[0])
                session = ConnectHelper.session_with_chosen_probe(
                    blocking=False, return_first=True,
                    options={"target_override": "cortex_m", "connect_mode": "attach",
                             "resume_on_disconnect": True})
                if session is None:
                    raise RuntimeError("No ST-Link found")
                session.open()
                board = nexus_swd.Board(session.target, elf)
                board.check_image()
                events.put(("connected",))
            elif cmd in ("run", "read", "idle") and board:
                gen = args[0]
                watching = cmd != "idle"
                if cmd == "run":
                    board.select(*args[1:])
                elif cmd == "read":
                    board.restart()
                else:
                    board.reset()
                    board.scenario = None
                    events.put(("status", "Board reset to idle"))
            elif cmd in ("disconnect", "quit"):
                if session:
                    session.close()
                session = board = None
                watching = False
                if cmd == "quit":
                    return
            if watching and board.poll():
                events.put(("capture", gen, board.text(), board.lost, board.dropped))
        except Exception as exc:          # unplugged, probe busy, wrong .elf
            events.put(("error", str(exc)))
            watching = False
            try:
                if session:
                    session.close()
            except Exception:
                pass
            session = board = None
            if cmd == "quit":
                return


class App:
    def __init__(self, root):
        self.root = root
        self.connected = False
        self.gen = 0                  # ignores updates from an earlier run
        self.commands = queue.Queue()
        self.events = queue.Queue()
        self.worker = threading.Thread(target=swd_worker,
                                       args=(self.commands, self.events), daemon=True)
        self.worker.start()
        self.capture = bytearray()
        self.rows = []
        self.unsaved = False
        root.title("NEXUS control panel")
        root.geometry("900x650")

        top = ttk.Frame(root, padding=6)
        top.pack(fill="x")
        self.elf = tk.StringVar(value=find_elf())
        ttk.Label(top, text=".elf").pack(side="left")
        ttk.Entry(top, textvariable=self.elf, width=60).pack(side="left", padx=4)
        ttk.Button(top, text="Browse", command=self.browse).pack(side="left")
        self.connect_btn = ttk.Button(top, text="Connect", command=self.toggle)
        self.connect_btn.pack(side="left", padx=4)

        run = ttk.Frame(root, padding=6)
        run.pack(fill="x")
        names = [f"{n}. {s}" for n, s in nd.SCENARIOS.items()]
        self.scn_box = ttk.Combobox(run, values=names, width=34, state="readonly")
        self.scn_box.current(0)
        self.scn_box.pack(side="left")
        self.inherit = tk.BooleanVar()
        ttk.Checkbutton(run, text="Priority inheritance (scenario 9)",
                        variable=self.inherit).pack(side="left", padx=8)
        ttk.Button(run, text="Run", command=self.run).pack(side="left")
        ttk.Button(run, text="Stop / idle", command=self.halt).pack(side="left", padx=4)
        ttk.Button(run, text="Read log", command=self.read_log).pack(side="left")

        files = ttk.Frame(root, padding=6)
        files.pack(fill="x")
        ttk.Button(files, text="Save capture", command=self.save).pack(side="left")
        ttk.Button(files, text="Open and decode", command=self.open).pack(side="left", padx=4)
        ttk.Button(files, text="Export CSV", command=self.export).pack(side="left")

        tabs = ttk.Notebook(root)
        tabs.pack(fill="both", expand=True, padx=6)
        self.tabs = tabs

        self.raw = tk.Text(tabs, wrap="none", state="disabled", font="TkFixedFont")
        tabs.add(self.raw, text="Raw")

        frame = ttk.Frame(tabs)
        tabs.add(frame, text="Decoded")
        widths = (50, 80, 60, 150, 90, 380)
        self.tree = ttk.Treeview(frame, columns=nd.FIELDS, show="headings")
        for col, width in zip(nd.FIELDS, widths):
            self.tree.heading(col, text=col)
            self.tree.column(col, width=width, stretch=col == "meaning")
        self.tree.tag_configure("WARN", background="#fff3bf", foreground="black")
        self.tree.tag_configure("FAULT", background="#ffc9c9", foreground="black")
        bar = ttk.Scrollbar(frame, command=self.tree.yview)
        self.tree.configure(yscrollcommand=bar.set)
        bar.pack(side="right", fill="y")
        self.tree.pack(fill="both", expand=True)

        self.status = tk.StringVar(value="Not connected")
        ttk.Label(root, textvariable=self.status, padding=6).pack(fill="x")

        root.protocol("WM_DELETE_WINDOW", self.close)
        if nexus_swd is None:
            self.status.set("pyocd not installed: offline decoding only")
        self.poll()

    # --- SWD --------------------------------------------------------------
    def browse(self):
        path = filedialog.askopenfilename(filetypes=[("Firmware", "*.elf")])
        if path:
            self.elf.set(path)

    def toggle(self):
        if self.connected:
            self.disconnect()
        elif nexus_swd is None or not self.elf.get():
            self.status.set("Install pyocd and choose the .elf first")
        else:
            self.status.set("Connecting...")
            self.commands.put(("connect", self.elf.get()))

    def set_connected(self, state):
        self.connected = state
        self.connect_btn["text"] = "Disconnect" if state else "Connect"

    def disconnect(self):
        self.gen += 1
        self.commands.put(("disconnect",))
        self.set_connected(False)
        self.status.set("Not connected")

    def start(self, command, *args, clear=True):
        if not self.connected:
            self.status.set("Connect first")
            return False
        if clear and not self.discard_ok():
            return False
        self.gen += 1
        if clear:
            self.set_capture(b"")
        self.commands.put((command, self.gen, *args))
        return True

    def run(self):
        number = self.scn_box.current() + 1
        flag = int(self.inherit.get() and number == 9)
        if self.start("run", number, flag):
            self.status.set(f"Starting {nd.title(number, flag)}...")

    def read_log(self):
        if self.start("read"):
            self.status.set("Reading the log...")

    def halt(self):
        self.start("idle", clear=False)

    def poll(self):
        while not self.events.empty():
            kind, *data = self.events.get()
            if kind == "connected":
                self.set_connected(True)
                self.status.set("Connected over SWD")
            elif kind == "status":
                self.status.set(data[0])
            elif kind == "error":
                self.set_connected(False)
                self.status.set(f"SWD error: {data[0]}")
            elif kind == "capture" and data[0] == self.gen:
                self.capture = bytearray(data[1].encode())
                self.unsaved = True
                self.show()
                if data[2] or data[3]:
                    self.status.set(f"{self.status.get()} | overwritten before read: "
                                    f"{data[2]}, dropped on board: {data[3]}")
        self.root.after(100, self.poll)

    # --- display ----------------------------------------------------------
    def set_capture(self, data):
        self.capture = bytearray(data)
        self.unsaved = False
        self.show()

    def show(self):
        text = self.capture.decode("utf-8", errors="replace").replace("\r", "")
        self.raw.configure(state="normal")
        self.raw.delete("1.0", "end")
        self.raw.insert("end", text)
        self.raw.configure(state="disabled")
        self.raw.see("end")

        scenario, inherit, self.rows = nd.decode(text, self.elf.get() or None)
        self.tree.delete(*self.tree.get_children())
        for row in self.rows:
            self.tree.insert("", "end", values=[row[f] for f in nd.FIELDS],
                             tags=(row["level"],))
        if self.rows:
            self.status.set(f"{nd.title(scenario, inherit)}: {nd.summary(self.rows)}")

    # --- files ------------------------------------------------------------
    def discard_ok(self):
        return not self.unsaved or messagebox.askyesno(
            "Unsaved capture", "Discard the current capture?")

    def save(self):
        if not self.capture:
            self.status.set("Nothing to save")
            return
        CAPTURE_DIR.mkdir(exist_ok=True)
        scenario = nd.decode(self.capture.decode("utf-8", "replace"))[0]
        stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
        path = filedialog.asksaveasfilename(
            initialdir=CAPTURE_DIR, defaultextension=".log",
            initialfile=f"nexus_s{scenario or 0}_{stamp}.log",
            filetypes=[("Capture", "*.log"), ("All files", "*.*")])
        if path:
            pathlib.Path(path).write_bytes(self.capture)
            self.unsaved = False
            self.status.set(f"Saved {path}")

    def open(self):
        if not self.discard_ok():
            return
        path = filedialog.askopenfilename(
            filetypes=[("Capture", "*.log *.txt *.csv"), ("All files", "*.*")])
        if path:
            self.disconnect()          # keep live data out of a loaded file
            self.set_capture(pathlib.Path(path).read_bytes())
            self.tabs.select(1)

    def export(self):
        if not self.rows:
            self.status.set("Nothing to export")
            return
        path = filedialog.asksaveasfilename(defaultextension=".csv",
                                            filetypes=[("CSV", "*.csv")])
        if path:
            nd.write_csv(path, self.rows)
            self.status.set(f"Exported {path}")

    def close(self):
        if self.discard_ok():
            self.commands.put(("quit",))
            self.worker.join(timeout=3)
            self.root.destroy()


if __name__ == "__main__":
    window = tk.Tk()
    App(window)
    window.mainloop()
