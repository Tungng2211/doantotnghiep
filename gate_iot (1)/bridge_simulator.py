import tkinter as tk
from tkinter import ttk, messagebox
from collections import deque
from dataclasses import dataclass
import time


@dataclass
class Vehicle:
    vid: int
    weight: float
    origin: str
    destination: str


class BridgeController:
    def __init__(self, logger):
        self.logger = logger
        self.max_weight = 1000.0
        self.window_sec = 30.0
        self.reset()

    def reset(self):
        self.queue_a = deque()
        self.queue_b = deque()
        self.on_bridge = []
        self.bridge_weight = 0.0

        self.active_dir = "A_TO_B"
        self.phase = "ACTIVE"  # ACTIVE | WAIT_DRAIN
        self.phase_remaining = self.window_sec

        self.next_vid = 1

        self.barrier_open = {"A": False, "B": False}
        self.loadcell_weight = {"A": 0.0, "B": 0.0}
        self.loadcell_active_until = {"A": 0.0, "B": 0.0}

        self.logger("Reset simulation")
        self.logger("Direction A->B ACTIVE")

    def set_params(self, max_weight: float, window_sec: float):
        self.max_weight = max_weight
        self.window_sec = window_sec
        self.logger(f"Params updated: max={self.max_weight:.1f}, window={self.window_sec:.1f}s")

    def add_vehicle(self, station: str, weight: float):
        if weight <= 0:
            self.logger("Reject add vehicle: weight must be > 0")
            return

        if station == "A":
            v = Vehicle(self.next_vid, weight, "A", "B")
            self.queue_a.append(v)
            self.logger(f"Queue A +V{v.vid} ({v.weight:.1f}g)")
        else:
            v = Vehicle(self.next_vid, weight, "B", "A")
            self.queue_b.append(v)
            self.logger(f"Queue B +V{v.vid} ({v.weight:.1f}g)")

        self.next_vid += 1

    def active_station(self):
        return "A" if self.active_dir == "A_TO_B" else "B"

    def _queue_for_station(self, station: str):
        return self.queue_a if station == "A" else self.queue_b

    def _mark_loadcell_detect(self, station: str, weight: float):
        self.loadcell_weight[station] = weight
        self.loadcell_active_until[station] = time.time() + 1.0

    def loadcell_is_active(self, station: str):
        return time.time() < self.loadcell_active_until[station]

    def trigger_entry(self, station: str):
        if self.phase != "ACTIVE":
            self.logger(f"Trigger {station}: blocked (WAIT_DRAIN)")
            return False

        if station != self.active_station():
            self.logger(f"Trigger {station}: blocked (direction is {self.active_dir})")
            return False

        q = self._queue_for_station(station)
        if not q:
            self.logger(f"Trigger {station}: no vehicle in queue")
            return False

        candidate = q[0]
        # Local loadcell sees the waiting vehicle before barrier decision.
        self._mark_loadcell_detect(station, candidate.weight)

        if self.bridge_weight + candidate.weight > self.max_weight:
            self.logger(
                f"Trigger {station}: blocked by weight ({self.bridge_weight + candidate.weight:.1f} > {self.max_weight:.1f})"
            )
            return False

        self.barrier_open[station] = True
        self.logger(f"Barrier {station}: OPEN")

        v = q.popleft()
        self.on_bridge.append(v)
        self.bridge_weight += v.weight
        self.logger(
            f"ENTER V{v.vid} {v.origin}->{v.destination} w={v.weight:.1f}g | bridge={self.bridge_weight:.1f}g"
        )
        return True

    def trigger_exit(self, station: str):
        # Exit is manual: operator triggers destination station when vehicle reaches end of bridge.
        for v in self.on_bridge:
            if v.destination == station:
                self.on_bridge.remove(v)
                self.bridge_weight -= v.weight
                if self.bridge_weight < 0:
                    self.bridge_weight = 0

                self.barrier_open[v.origin] = False
                self.logger(f"Barrier {v.origin}: CLOSED")

                self.logger(
                    f"EXIT V{v.vid} at {v.destination} | bridge={self.bridge_weight:.1f}g"
                )
                return True

        self.logger(f"Trigger {station}: no vehicle to EXIT")
        return False

    def _switch_to_wait_drain(self):
        self.phase = "WAIT_DRAIN"
        self.phase_remaining = 0.0
        if self.active_dir == "A_TO_B":
            self.logger("Window end: A RED, B YELLOW (wait drain)")
        else:
            self.logger("Window end: B RED, A YELLOW (wait drain)")

    def _switch_direction(self):
        self.active_dir = "B_TO_A" if self.active_dir == "A_TO_B" else "A_TO_B"
        self.phase = "ACTIVE"
        self.phase_remaining = self.window_sec
        self.logger(f"Direction switched: {self.active_dir} ACTIVE")

    def tick(self, dt_sec: float):
        # Time window handling
        if self.phase == "ACTIVE":
            self.phase_remaining -= dt_sec
            if self.phase_remaining <= 0:
                self._switch_to_wait_drain()

        # Drain done -> switch direction
        if self.phase == "WAIT_DRAIN" and len(self.on_bridge) == 0:
            self._switch_direction()


class BridgeSimApp:
    def __init__(self, root):
        self.root = root
        self.root.title("Bridge Control Simulator - 2 Stations")
        self.root.geometry("1180x760")

        self.log_lines = 0
        self.log_text = None
        self._pending_logs = []

        self.last_tick = time.time()

        self._build_ui()
        self.controller = BridgeController(self.log)
        self._flush_pending_logs()
        self._refresh_ui()
        self._loop()

    def _build_ui(self):
        top = ttk.Frame(self.root, padding=10)
        top.pack(fill=tk.X)

        ttk.Label(top, text="Max Weight (g)").pack(side=tk.LEFT)
        self.max_var = tk.StringVar(value="1000")
        ttk.Entry(top, textvariable=self.max_var, width=10).pack(side=tk.LEFT, padx=6)

        ttk.Label(top, text="Window N (s)").pack(side=tk.LEFT)
        self.window_var = tk.StringVar(value="30")
        ttk.Entry(top, textvariable=self.window_var, width=10).pack(side=tk.LEFT, padx=6)

        ttk.Button(top, text="Apply Params", command=self.apply_params).pack(side=tk.LEFT, padx=8)
        ttk.Button(top, text="Reset", command=self.reset_sim).pack(side=tk.LEFT)

        status = ttk.Frame(self.root, padding=(10, 0))
        status.pack(fill=tk.X)

        self.phase_lbl = ttk.Label(status, text="Phase: -", font=("Segoe UI", 10, "bold"))
        self.phase_lbl.pack(side=tk.LEFT, padx=(0, 12))

        self.dir_lbl = ttk.Label(status, text="Direction: -", font=("Segoe UI", 10, "bold"))
        self.dir_lbl.pack(side=tk.LEFT, padx=(0, 12))

        self.timer_lbl = ttk.Label(status, text="Remain: -", font=("Segoe UI", 10, "bold"))
        self.timer_lbl.pack(side=tk.LEFT)

        sensors = ttk.Frame(self.root, padding=(10, 4))
        sensors.pack(fill=tk.X)

        self.barrier_a_lbl = ttk.Label(sensors, text="Barrier A: CLOSED", font=("Segoe UI", 9, "bold"))
        self.barrier_a_lbl.pack(side=tk.LEFT, padx=(0, 12))
        self.barrier_b_lbl = ttk.Label(sensors, text="Barrier B: CLOSED", font=("Segoe UI", 9, "bold"))
        self.barrier_b_lbl.pack(side=tk.LEFT, padx=(0, 18))

        self.lc_a_lbl = ttk.Label(sensors, text="Loadcell A: IDLE", font=("Segoe UI", 9))
        self.lc_a_lbl.pack(side=tk.LEFT, padx=(0, 10))
        self.lc_b_lbl = ttk.Label(sensors, text="Loadcell B: IDLE", font=("Segoe UI", 9))
        self.lc_b_lbl.pack(side=tk.LEFT)

        lights = ttk.Frame(self.root, padding=(10, 6))
        lights.pack(fill=tk.X)

        self.light_a = tk.Label(lights, text="Station A", width=18, bg="#b0b0b0", fg="black")
        self.light_a.pack(side=tk.LEFT, padx=5)
        self.light_b = tk.Label(lights, text="Station B", width=18, bg="#b0b0b0", fg="black")
        self.light_b.pack(side=tk.LEFT, padx=5)

        middle = ttk.Frame(self.root, padding=10)
        middle.pack(fill=tk.BOTH, expand=True)

        self._build_station_panel(middle, "A", 0)
        self._build_station_panel(middle, "B", 1)

        bridge = ttk.LabelFrame(middle, text="Bridge", padding=8)
        bridge.grid(row=0, column=2, sticky="nsew", padx=(8, 0))
        middle.columnconfigure(0, weight=1)
        middle.columnconfigure(1, weight=1)
        middle.columnconfigure(2, weight=1)
        middle.rowconfigure(0, weight=1)

        self.bridge_weight_lbl = ttk.Label(bridge, text="Bridge Weight: 0", font=("Segoe UI", 11, "bold"))
        self.bridge_weight_lbl.pack(anchor="w", pady=(0, 6))

        ttk.Label(bridge, text="Vehicles on bridge:").pack(anchor="w")
        self.bridge_list = tk.Listbox(bridge, height=16)
        self.bridge_list.pack(fill=tk.BOTH, expand=True)

        bottom = ttk.LabelFrame(self.root, text="Event Log", padding=8)
        bottom.pack(fill=tk.BOTH, expand=True, padx=10, pady=(0, 10))

        self.log_text = tk.Text(bottom, height=14, state="disabled")
        self.log_text.pack(fill=tk.BOTH, expand=True)

    def _build_station_panel(self, parent, name, col):
        frame = ttk.LabelFrame(parent, text=f"Station {name}", padding=8)
        frame.grid(row=0, column=col, sticky="nsew", padx=(0 if col == 0 else 8, 0))

        ttk.Label(frame, text="Vehicle Weight (g)").pack(anchor="w")
        entry_var = tk.StringVar(value="300")
        entry = ttk.Entry(frame, textvariable=entry_var)
        entry.pack(fill=tk.X, pady=(0, 6))

        ttk.Button(frame, text="Add Vehicle", command=lambda s=name, v=entry_var: self.add_vehicle(s, v)).pack(fill=tk.X)
        ttk.Button(frame, text=f"Trigger Sensor {name}", command=lambda s=name: self.trigger_station(s)).pack(fill=tk.X, pady=(6, 10))

        ttk.Label(frame, text="Queue:").pack(anchor="w")
        qlist = tk.Listbox(frame, height=18)
        qlist.pack(fill=tk.BOTH, expand=True)

        if name == "A":
            self.queue_a_list = qlist
        else:
            self.queue_b_list = qlist

    def log(self, text):
        ts = time.strftime("%H:%M:%S")
        line = f"[{ts}] {text}\n"

        if self.log_text is None:
            self._pending_logs.append(line)
            return

        self.log_lines += 1

        self.log_text.configure(state="normal")
        self.log_text.insert("end", line)
        if self.log_lines > 600:
            self.log_text.delete("1.0", "3.0")
            self.log_lines -= 2
        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    def _flush_pending_logs(self):
        if self.log_text is None or not self._pending_logs:
            return

        self.log_text.configure(state="normal")
        for line in self._pending_logs:
            self.log_lines += 1
            self.log_text.insert("end", line)
        self._pending_logs.clear()

        if self.log_lines > 600:
            extra = self.log_lines - 600
            self.log_text.delete("1.0", f"{extra + 1}.0")
            self.log_lines = 600

        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    def apply_params(self):
        try:
            max_w = float(self.max_var.get())
            win = float(self.window_var.get())
            if max_w <= 0 or win <= 0:
                raise ValueError
        except ValueError:
            messagebox.showerror("Invalid", "Parameters must be positive numbers")
            return

        self.controller.set_params(max_w, win)

    def reset_sim(self):
        self.controller.reset()

    def add_vehicle(self, station: str, var: tk.StringVar):
        try:
            w = float(var.get())
        except ValueError:
            messagebox.showerror("Invalid", "Weight must be a number")
            return
        self.controller.add_vehicle(station, w)

    def trigger_station(self, station: str):
        c = self.controller

        # Active source station handles ENTER. Opposite station handles EXIT.
        if station == c.active_station():
            entered = c.trigger_entry(station)
            if not entered:
                q = c._queue_for_station(station)
                if q:
                    candidate = q[0]
                    if c.bridge_weight + candidate.weight > c.max_weight:
                        messagebox.showwarning(
                            "Overload",
                            (
                                "Overload: cannot enter bridge.\n"
                                f"Current={c.bridge_weight:.1f} g, next={candidate.weight:.1f} g, max={c.max_weight:.1f} g"
                            ),
                        )
        else:
            c.trigger_exit(station)

        # If window ended and bridge is drained by manual EXIT, switch direction immediately.
        if c.phase == "WAIT_DRAIN" and len(c.on_bridge) == 0:
            c._switch_direction()

    def _refresh_ui(self):
        c = self.controller

        self.phase_lbl.config(text=f"Phase: {c.phase}")
        self.dir_lbl.config(text=f"Direction: {c.active_dir}")
        self.timer_lbl.config(text=f"Remain: {max(c.phase_remaining, 0):.1f}s")
        self.bridge_weight_lbl.config(text=f"Bridge Weight: {c.bridge_weight:.1f} / {c.max_weight:.1f} g")

        self.barrier_a_lbl.config(text=f"Barrier A: {'OPEN' if c.barrier_open['A'] else 'CLOSED'}")
        self.barrier_b_lbl.config(text=f"Barrier B: {'OPEN' if c.barrier_open['B'] else 'CLOSED'}")

        if c.loadcell_is_active("A"):
            self.lc_a_lbl.config(text=f"Loadcell A: DETECT {c.loadcell_weight['A']:.1f} g")
        else:
            self.lc_a_lbl.config(text="Loadcell A: IDLE")

        if c.loadcell_is_active("B"):
            self.lc_b_lbl.config(text=f"Loadcell B: DETECT {c.loadcell_weight['B']:.1f} g")
        else:
            self.lc_b_lbl.config(text="Loadcell B: IDLE")

        # Traffic lights
        if c.phase == "ACTIVE" and c.active_dir == "A_TO_B":
            self.light_a.config(bg="#20c997", text="Station A GREEN")
            self.light_b.config(bg="#dc3545", text="Station B RED")
        elif c.phase == "ACTIVE" and c.active_dir == "B_TO_A":
            self.light_a.config(bg="#dc3545", text="Station A RED")
            self.light_b.config(bg="#20c997", text="Station B GREEN")
        elif c.phase == "WAIT_DRAIN" and c.active_dir == "A_TO_B":
            self.light_a.config(bg="#dc3545", text="Station A RED")
            self.light_b.config(bg="#ffc107", text="Station B YELLOW")
        else:
            self.light_a.config(bg="#ffc107", text="Station A YELLOW")
            self.light_b.config(bg="#dc3545", text="Station B RED")

        self.queue_a_list.delete(0, tk.END)
        for v in c.queue_a:
            self.queue_a_list.insert(tk.END, f"V{v.vid} {v.weight:.1f}g")

        self.queue_b_list.delete(0, tk.END)
        for v in c.queue_b:
            self.queue_b_list.insert(tk.END, f"V{v.vid} {v.weight:.1f}g")

        self.bridge_list.delete(0, tk.END)
        for v in c.on_bridge:
            self.bridge_list.insert(
                tk.END,
                f"V{v.vid} {v.origin}->{v.destination} {v.weight:.1f}g",
            )

    def _loop(self):
        now = time.time()
        dt = now - self.last_tick
        self.last_tick = now

        # Cap dt to reduce jump if window is inactive.
        if dt > 0.6:
            dt = 0.6

        self.controller.tick(dt)
        self._refresh_ui()
        self.root.after(200, self._loop)


if __name__ == "__main__":
    root = tk.Tk()
    app = BridgeSimApp(root)
    root.mainloop()
