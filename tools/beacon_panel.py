# ============================================================================  
# beacon_panel.py — панель управления маяком RP2040_CW_Beacon  
# Стек: Tkinter + pyserial + threading/queue (по образцу JTTY_receiver)  
# Протокол: команды GTX/STMON/TXSTOP, телеметрия [ST] state=.. mode=.. freq=..  
#           sym=i/N ch=U+XXXX  
# ============================================================================  
  
import queue  
import re  
import threading  
import time  
import tkinter as tk  
from tkinter import ttk, scrolledtext  
  
try:  
    import serial  
    from serial.tools import list_ports  
except ImportError:  
    serial = None  
    list_ports = None  
  
# ----------------------------------------------------------------------------  
# Конфиг  
# ----------------------------------------------------------------------------  
BAUD          = 115200          # USB CDC — baud формальный, но pyserial требует  
READ_TIMEOUT  = 0.1             # с, таймаут чтения в reader-потоке  
RECONNECT_S   = 2.0             # пауза между попытками переподключения  
LOG_FILE      = "beacon_panel_log.jsonl"  
  
MODES = ["CW", "JTTY", "RTTY", "HELL", "WHELL", "RSID"]  
# подсказка параметра по моде: CW=WPM, RTTY=INV(0/1), RSID=код 0..255  
PARAM_HINT = {"CW": "WPM", "RTTY": "INV", "RSID": "код",  
              "JTTY": "", "HELL": "", "WHELL": ""}  
  
ST_RE = re.compile(  
    r"^\[ST\]\s+state=(\d+)"  
    r"(?:\s+mode=(\S+))?"  
    r"(?:\s+freq=(\d+))?"  
    r"(?:\s+sym=(\d+)/(\d+))?"  
    r"(?:\s+ch=U\+([0-9A-Fa-f]{4}))?"  
)  
  
STATE_NAMES = {  
    0: "INIT", 1: "SELF_TEST", 2: "IDLE", 3: "WAIT_WINDOW",  
    4: "WAIT_GPS", 5: "WAIT_SENS", 6: "TX_PREPARE", 7: "TX_ACTIVE",  
    8: "TX_STOP", 9: "ERROR", 10: "RECOVERY",  
}  
  
  
# ----------------------------------------------------------------------------  
# Serial reader/writer — потоки, общение с GUI через очереди  
# ----------------------------------------------------------------------------  
class SerialWorker(threading.Thread):  
    """Читает COM -> ui_q; пишет tx_q -> COM. Переживает обрывы (RENUM)."""  
  
    def __init__(self, ui_q, tx_q):  
        super().__init__(daemon=True)  
        self.ui_q = ui_q  
        self.tx_q = tx_q  
        self.port_name = None  
        self._stop = threading.Event()  
        self._ser = None  
        self._lock = threading.Lock()  
  
    def set_port(self, name):  
        with self._lock:  
            self.port_name = name  
        self._close()  
  
    def stop(self):  
        self._stop.set()  
        self._close()  
  
    def _close(self):  
        with self._lock:  
            if self._ser:  
                try:  
                    self._ser.close()  
                except Exception:  
                    pass  
                self._ser = None  
  
    def run(self):  
        buf = b""  
        while not self._stop.is_set():  
            if serial is None:  
                self.ui_q.put(("sys", "pyserial не установлен: pip install pyserial"))  
                time.sleep(5)  
                continue  
  
            if self._ser is None:  
                port = self.port_name  
                if not port:  
                    time.sleep(0.3)  
                    continue  
                try:  
                    self._ser = serial.Serial(port, BAUD, timeout=READ_TIMEOUT)  
                    self.ui_q.put(("sys", f"порт {port} открыт"))  
                    self.ui_q.put(("conn", port))  
                except Exception as e:  
                    self.ui_q.put(("sys", f"порт {port}: {e}; повтор через {RECONNECT_S}с"))  
                    time.sleep(RECONNECT_S)  
                    continue  
  
            # --- TX: забираем команды из очереди ---  
            try:  
                while True:  
                    cmd = self.tx_q.get_nowait()  
                    self._ser.write(cmd.encode("utf-8") + b"\r\n")  
            except queue.Empty:  
                pass  
            except Exception as e:  
                self.ui_q.put(("sys", f"ошибка записи: {e}; переподключение"))  
                self._close()  
                self.ui_q.put(("disc", ""))  
                continue  
  
            # --- RX: читаем, режем на строки ---  
            try:  
                chunk = self._ser.read(256)  
            except Exception as e:  
                self.ui_q.put(("sys", f"обрыв порта: {e}; переподключение"))  
                self._close()  
                self.ui_q.put(("disc", ""))  
                continue  
  
            if chunk:  
                buf += chunk  
                while b"\n" in buf:  
                    line, buf = buf.split(b"\n", 1)  
                    text = line.decode("utf-8", errors="replace").rstrip("\r")  
                    if text:  
                        self.ui_q.put(("rx", text))  
            else:  
                time.sleep(0.01)  
  
  
# ----------------------------------------------------------------------------  
# GUI  
# ----------------------------------------------------------------------------  
class BeaconPanel(tk.Tk):  
  
    def __init__(self):  
        super().__init__()  
        self.title("RP2040 Beacon Panel")  
        self.geometry("860x560")  
  
        self.ui_q = queue.Queue()  
        self.tx_q = queue.Queue()  
        self.worker = SerialWorker(self.ui_q, self.tx_q)  
        self.worker.start()  
  
        self._build_ui()  
        self.after(50, self._drain_queue)  
        self.protocol("WM_DELETE_WINDOW", self._on_close)  
  
    # --- виджеты -----------------------------------------------------------  
    def _build_ui(self):  
        top = ttk.Frame(self)  
        top.pack(fill="x", padx=6, pady=4)  
  
        ttk.Label(top, text="Порт:").pack(side="left")  
        self.port_var = tk.StringVar()  
        self.port_box = ttk.Combobox(top, textvariable=self.port_var, width=12)  
        self.port_box.pack(side="left", padx=4)  
        ttk.Button(top, text="Обновить", command=self._refresh_ports).pack(side="left")  
        ttk.Button(top, text="Подключить", command=self._connect).pack(side="left", padx=4)  
        ttk.Button(top, text="STMON 1", command=lambda: self._send("STMON 1")).pack(side="left", padx=4)  
        ttk.Button(top, text="Очистить", command=self._log_clear).pack(side="left", padx=4)  
        ttk.Button(top, text="Копировать", command=self._log_copy_all).pack(side="left", padx=4)  
        self._refresh_ports()  
  
        # лог-чат  
        self.log = scrolledtext.ScrolledText(self, state="disabled", wrap="word",  
                                           font=("Consolas", 10))  
        self.log.pack(fill="both", expand=True, padx=6, pady=4)  
        self.log.tag_config("sys", foreground="gray")  
        self.log.tag_config("tx", foreground="blue")  
        self.log.tag_config("st", foreground="darkgreen")  
        # Ctrl+A — выделить всё; Ctrl+C работает и в disabled-виджете  
        self.log.bind("<Control-a>", self._log_select_all)  
        self.log.bind("<Control-A>", self._log_select_all)  
        # ПКМ — контекстное меню  
        menu = tk.Menu(self.log, tearoff=0)  
        menu.add_command(label="Копировать всё", command=self._log_copy_all)  
        menu.add_command(label="Очистить", command=self._log_clear)  
        self.log.bind("<Button-3>",  
                      lambda e: menu.tk_popup(e.x_root, e.y_root))  
  
        # панель передачи  
        tx = ttk.LabelFrame(self, text="Передача (GTX)")  
        tx.pack(fill="x", padx=6, pady=4)  
  
        ttk.Label(tx, text="Мода:").grid(row=0, column=0, sticky="w")  
        self.mode_var = tk.StringVar(value="CW")  
        self.mode_box = ttk.Combobox(tx, textvariable=self.mode_var,  
                                     values=MODES, width=7, state="readonly")  
        self.mode_box.grid(row=0, column=1, padx=4)  
        self.mode_box.bind("<<ComboboxSelected>>", self._on_mode)  
  
        ttk.Label(tx, text="Частота, Гц:").grid(row=0, column=2, sticky="w")  
        self.freq_var = tk.StringVar(value="14097000")  
        self.freq_ent = ttk.Entry(tx, textvariable=self.freq_var, width=12)  
        self.freq_ent.grid(row=0, column=3, padx=4)  
        self._entry_menu(self.freq_ent)  
  
        self.param_lbl = ttk.Label(tx, text="WPM:")  
        self.param_lbl.grid(row=0, column=4, sticky="w")  
        self.param_var = tk.StringVar(value="20")  
        self.param_ent = ttk.Entry(tx, textvariable=self.param_var, width=6)  
        self.param_ent.grid(row=0, column=5, padx=4)  
        self._entry_menu(self.param_ent)  
  
        ttk.Label(tx, text="Текст:").grid(row=1, column=0, sticky="w")  
        self.text_var = tk.StringVar(value="TEST RU0AOG")  
        self.text_ent = ttk.Entry(tx, textvariable=self.text_var, width=60)  
        self.text_ent.grid(row=1, column=1, columnspan=5, sticky="we", padx=4)  
        self._entry_menu(self.text_ent)  
  
        ttk.Button(tx, text="Передать", command=self._send_gtx).grid(row=1, column=6, padx=4)  
        self.stop_btn = ttk.Button(tx, text="СТОП", command=lambda: self._send("TXSTOP"))  
        self.stop_btn.grid(row=1, column=7, padx=4)  
  
        # строка ручных команд  
        cmd = ttk.Frame(self)  
        cmd.pack(fill="x", padx=6, pady=4)  
        ttk.Label(cmd, text="Команда:").pack(side="left")  
        self.cmd_var = tk.StringVar()  
        ent = ttk.Entry(cmd, textvariable=self.cmd_var)  
        ent.pack(side="left", fill="x", expand=True, padx=4)  
        ent.bind("<Return>", lambda e: self._send(self.cmd_var.get()))  
        self._entry_menu(ent)  
        ttk.Button(cmd, text="Отправить",  
                   command=lambda: self._send(self.cmd_var.get())).pack(side="left")  
  
        # статус-бар  
        self.status_var = tk.StringVar(value="нет соединения")  
        ttk.Label(self, textvariable=self.status_var, relief="sunken",  
                  anchor="w", font=("Consolas", 10)).pack(fill="x", side="bottom")  
  
    # --- логика ------------------------------------------------------------  
    def _refresh_ports(self):  
        ports = [p.device for p in list_ports.comports()] if list_ports else []  
        self.port_box["values"] = ports  
        if ports and not self.port_var.get():  
            self.port_var.set(ports[0])  
  
    def _connect(self):  
        self.worker.set_port(self.port_var.get())  
  
    def _on_mode(self, _=None):  
        hint = PARAM_HINT.get(self.mode_var.get(), "")  
        self.param_lbl.config(text=(hint + ":") if hint else "Парам:")  
        self.param_ent.config(state="normal" if hint else "disabled")  
  
    def _send(self, cmd):  
        cmd = (cmd or "").strip()  
        if not cmd:  
            return  
        self.tx_q.put(cmd)  
        self._log(">> " + cmd, "tx")  
        self.cmd_var.set("")  
  
    def _send_gtx(self):  
        mode = self.mode_var.get()  
        freq = self.freq_var.get().strip()  
        param = self.param_var.get().strip()  
        text = self.text_var.get()  
        if not freq.isdigit():  
            self._log("!! частота должна быть в Гц", "sys")  
            return  
        parts = ["GTX", mode, freq]  
        if PARAM_HINT.get(mode) and param:  
            parts.append(param)  
        parts.append(text)  
        self._send(" ".join(parts))  
  
    def _drain_queue(self):  
        try:  
            while True:  
                kind, text = self.ui_q.get_nowait()  
                if kind == "rx":  
                    m = ST_RE.match(text)  
                    if m:  
                        self._update_status(m)  
                        self._log(text, "st")  
                    else:  
                        self._log(text)  
                elif kind == "conn":  
                    self.status_var.set(f"подключено: {text}")  
                    self.tx_q.put("STMON 1")   # телеметрия — автоматически  
                elif kind == "disc":  
                    self.status_var.set("нет соединения")  
                else:  
                    self._log(text, "sys")  
        except queue.Empty:  
            pass  
        self.after(50, self._drain_queue)  
  
    def _update_status(self, m):  
        st = int(m.group(1))  
        name = STATE_NAMES.get(st, f"ST{st}")  
        mode = m.group(2) or "-"  
        freq = m.group(3) or "-"  
        idx, total = m.group(4), m.group(5)  
        ch = m.group(6)  
        sym = ""  
        if ch:  
            cp = int(ch, 16)  
            sym = f" '{chr(cp)}'" if 0x20 <= cp < 0x7F or 0x400 <= cp <= 0x4FF else ""  
        prog = f" sym={idx}/{total}" if idx else ""  
        self.status_var.set(f"{name}  mode={mode}  freq={freq}{prog}{sym}")  

    def _log_select_all(self, _=None):  
        self.log.tag_add("sel", "1.0", "end")  
        return "break"  
  
    def _log_copy_all(self):  
        self.log.tag_add("sel", "1.0", "end")  
        self.log.event_generate("<<Copy>>")  
  
    def _log_clear(self):  
        self.log.config(state="normal")  
        self.log.delete("1.0", "end")  
        self.log.config(state="disabled")  

    def _entry_menu(self, w):  
        """ПКМ-меню Вырезать/Копировать/Вставить + Ctrl+V/C/X в любой раскладке."""  
        menu = tk.Menu(w, tearoff=0)  
        menu.add_command(label="Вырезать",  command=lambda: w.event_generate("<<Cut>>"))  
        menu.add_command(label="Копировать", command=lambda: w.event_generate("<<Copy>>"))  
        menu.add_command(label="Вставить",  command=lambda: w.event_generate("<<Paste>>"))  
        w.bind("<Button-3>", lambda e: menu.tk_popup(e.x_root, e.y_root))  
        # Биндинги по keycode (физическая клавиша) — работают в любой раскладке.  
        # Windows keycodes: V=86, C=67, X=88, A=65  
        def _on_ctrl_key(e):  
            if not (e.state & 0x4):          # Ctrl не зажат — пропускаем  
                return  
            ev = {86: "<<Paste>>", 67: "<<Copy>>", 88: "<<Cut>>"}.get(e.keycode)  
            if ev:  
                e.widget.event_generate(ev)  
                return "break"  
        w.bind("<KeyPress>", _on_ctrl_key, add="+")  

    def _log(self, text, tag=None):  
        self.log.config(state="normal")  
        self.log.insert("end", text + "\n", tag)  
        # держим не более ~5000 строк — обрезаем старые  
        if int(self.log.index("end-1c").split(".")[0]) > 5000:  
            self.log.delete("1.0", "1000.0")  
        self.log.see("end")  
        self.log.config(state="disabled")  
  
    def _on_close(self):  
        self.worker.stop()  
        self.destroy()  
  
  
if __name__ == "__main__":  
    BeaconPanel().mainloop()

