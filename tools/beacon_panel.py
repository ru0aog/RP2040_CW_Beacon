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
HB_PERIOD_MS  = 10000           # период PING (10 с)    
HB_TIMEOUT_S  = 12.0            # нет PONG дольше — NO LINK (с запасом к 10 с)    
HB_FLASH_MS   = 120             # длительность вспышки лампы на PONG    

LOG_FILE      = "beacon_panel_log.jsonl"   # TODO: JSONL-лог сессии (пока не используется)    
  
MODES = [
    "CW", "RTTY",
    "AX25", "CONTESTIA", "DOMINOEX", "FSQ", "HELL",
    "IFKP", "JTTY", "MFSK16", "OLIVIA", "THOR", "WHELL",
    "RSID",
]
PARAM_HINT = {
    "CW": "WPM", "RTTY": "бод", "RSID": "код",
    "FSQ": "Скорость", "IFKP": "Скорость",
    "THOR": "Подмода", "DOMINOEX": "Подмода",
    "OLIVIA": "Тон/Полоса", "CONTESTIA": "Тон/Полоса",
    "JTTY": "", "HELL": "", "WHELL": "",
    "AX25": "", "MFSK16": "",
}
CW_WPM_PRESETS = ("12", "15", "18", "20", "25", "30", "35", "40")

# Подрежимы для многорежимных мод: имя -> (числовой_param_GTX, код_RSID_по_rsid_defs.cxx)
SUBMODE_MAP = {
    "FSQ": {
        "FSQ-1.5": (15, 0), "FSQ-2": (20, 0), "FSQ-3": (30, 0),
        "FSQ-4.5": (45, 0), "FSQ-6": (60, 0),
    },
    "IFKP": {
        "IFKP 0.5": (5, 1171), "IFKP 1.0": (10, 1171), "IFKP 2.0": (20, 1171),
    },
    "THOR": {
        "THOR 4": (4, 136), "THOR 5": (5, 139), "THOR 8": (8, 137),
        "THOR 11": (11, 143), "THOR 16": (16, 138), "THOR 22": (22, 145),
    },
    "DOMINOEX": {
        "EX 4": (4, 84), "EX 5": (5, 85), "EX 8": (8, 86),
        "EX 11": (11, 87), "EX 16": (16, 88), "EX 22": (22, 90),
    },
    "OLIVIA": {
        "4/125": (40125, 203), "4/250": (40250, 75),
        "8/250": (80250, 69), "8/500": (80500, 72),
        "16/500": (160500, 70), "16/1000": (161000, 73), "32/1000": (321000, 71),
    },
    "CONTESTIA": {
        "4/125": (40125, 204), "4/250": (40250, 55),
        "8/250": (80250, 49), "8/500": (80500, 52),
        "16/500": (160500, 50), "16/1000": (161000, 53), "32/1000": (321000, 51),
    },
}
SUBMODE_DEFAULTS = {
    "FSQ": "FSQ-4.5", "IFKP": "IFKP 1.0", "THOR": "THOR 11",
    "DOMINOEX": "EX 8", "OLIVIA": "8/250", "CONTESTIA": "8/250",
}

RSID_NAMES = {
    "26": "CW", "39": "RTTY45", "40": "RTTY50", "41": "RTTY75",
    "104": "FELD_HELL", "106": "HELL_80",
    "203": "OLIVIA 4/125", "75": "OLIVIA 4/250", "69": "OLIVIA 8/250",
    "72": "OLIVIA 8/500", "70": "OLIVIA 16/500", "73": "OLIVIA 16/1000", "71": "OLIVIA 32/1000",
    "204": "CONTESTIA 4/125", "55": "CONTESTIA 4/250", "49": "CONTESTIA 8/250",
    "52": "CONTESTIA 8/500", "50": "CONTESTIA 16/500", "53": "CONTESTIA 16/1000", "51": "CONTESTIA 32/1000",
    "60": "MFSK8", "57": "MFSK16", "147": "MFSK32",
    "136": "THOR 4", "139": "THOR 5", "137": "THOR 8", "143": "THOR 11", "138": "THOR 16", "145": "THOR 22",
    "84": "DOMINOEX 4", "85": "DOMINOEX 5", "86": "DOMINOEX 8", "87": "DOMINOEX 11", "88": "DOMINOEX 16", "90": "DOMINOEX 22",
    "1171": "IFKP",
}
RSID_PRESETS = tuple(RSID_NAMES.keys())

MODE_TO_RSID = {
    "CW": 26, "RTTY": 39, "HELL": 104,
    "OLIVIA": 69, "CONTESTIA": 49, "MFSK16": 57,
    "THOR": 143, "DOMINOEX": 86,
    "IFKP": 1171,
}
  
ST_RE = re.compile(    
    r"\[ST\]\s+state=(\d+)"    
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
    
    def disconnect(self):      
        """Отключить и не переподключаться — сбросить имя порта."""      
        with self._lock:      
            self.port_name = None      
        self._close()      
        self.ui_q.put(("disc", ""))   # GUI: кнопка «Подключить», OFFLINE, стоп heartbeat    
  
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
        self.geometry("600x480")                     # размеры окна
        self.minsize(600, 420)   # ниже — панели начнут обрезаться  
  
        self.ui_q = queue.Queue()  
        self.tx_q = queue.Queue()  
        self.worker = SerialWorker(self.ui_q, self.tx_q)  
        self.worker.start()  
  
        self._build_ui()    
        self._last_pong = None   # время последнего PONG (None — порт закрыт)    
        self._hb_job = None      # after-идентификатор heartbeat-цикла    
        self._flash_job = None   # after-идентификатор вспышки лампы    
        self._lamp_color = "gray"  # текущий «базовый» цвет лампы      
        self._st_state = None      # последнее state из [ST] — для цвета вспышки        
        self._prog_job = None      # after-идентификатор интерполяции бара    
        self._prog_frac = 0.0      # дробная часть позиции бара (символы)    
        self._prog_idx = 0         # последний подтверждённый [ST] индекс    
        self._prog_total = 0    
        self._prog_sym_ms = 0.0    # длительность символа, мс (RTTY)      
        self._stmon_on = False     # STMON: телеметрия [ST] вкл/выкл
        self._rev_on = False       # GREV: глобальное зеркалирование тонов (LSB)
        self._beacon_freq = None   # последняя известная частота [FREQ_PANEL] маяка
        self._pending_gtx = None   # отложенная команда основной моды после RSID
        self._rsid_seen_tx = False # флаг: RSID уже вошёл в TX_ACTIVE (state=7)
        self._pending_job = None   # after-таймер паузы между RSID и модой
        self._probe_ports = []     # очередь портов для автопоиска маяка
        self._probing = False      # активен режим проверки порта на ответ PONG
        self._probe_job = None     # таймер ожидания ответа от проверяемого порта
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
        self.conn_btn = ttk.Button(top, text="Подключить", command=self._connect)  
        self.conn_btn.pack(side="left", padx=4)  
        ttk.Button(top, text="Обновить", command=self._refresh_ports).pack(side="left")    
        ttk.Button(top, text="Очистить лог", command=self._log_clear).pack(side="left", padx=4)  
        ttk.Button(top, text="Копировать", command=self._log_copy_all).pack(side="left", padx=4)  
        self._refresh_ports()  
        # автоподключение: если порт один — берём его; если несколько — первый  
        self.after(500, self._auto_connect)  
  
        # статус-бар — pack ДО лога: при сжатии окна лог ужимается первым    
        self.status_var = tk.StringVar(value=" нет соединения")
        ttk.Label(self, textvariable=self.status_var, relief="sunken",      
                  anchor="w", font=("Consolas", 10),  
                  padding=(6, 0)).pack(fill="x", side="bottom")      
  
        # лог-чат — создаём здесь, pack — в конце _build_ui (последним)      
        self.log = scrolledtext.ScrolledText(self, wrap="word",        
                                           font=("Consolas", 10))        
        # read-only без state="disabled": выделение работает,  
        # ввод блокируем; Ctrl-комбинации — по keycode (любая раскладка)  
        def _log_readonly(e):  
            if e.state & 0x4:                      # Ctrl зажат  
                if e.keycode == 67:                # Ctrl+C — копировать выделенное  
                    self.log.event_generate("<<Copy>>")  
                elif e.keycode == 65:              # Ctrl+A — выделить всё  
                    self.log.tag_add("sel", "1.0", "end-1c")  
                return "break"  
            return "break"  
        self.log.bind("<Key>", _log_readonly)  
        self.log.tag_config("sys", foreground="gray")  
        self.log.tag_config("tx", foreground="blue")  
        self.log.tag_config("st", foreground="darkgreen")  
        # Ctrl+A — выделить всё; по keycode (A=65) — работает в любой раскладке    
        self.log.bind("<Control-a>", self._log_select_all)    
        self.log.bind("<Control-A>", self._log_select_all)    
        def _log_ctrl_key(e):    
            if (e.state & 0x4) and e.keycode == 65:   # Ctrl + физическая A    
                return self._log_select_all()    
        self.log.bind("<KeyPress>", _log_ctrl_key, add="+")    
        # ПКМ — контекстное меню  
        menu = tk.Menu(self.log, tearoff=0)    
        menu.add_command(label="Копировать",  
                         command=lambda: self.log.event_generate("<<Copy>>"))  
        menu.add_command(label="Копировать всё", command=self._log_copy_all)    
        menu.add_command(label="Очистить", command=self._log_clear)    
        self.log.bind("<Button-3>",  
                      lambda e: menu.tk_popup(e.x_root, e.y_root))  
  
        # рамка состояния: лампа + mode/freq/sym + прогресс + кнопки команд  
        st = ttk.LabelFrame(self, text="Состояние")  
        st.pack(fill="x", padx=6, pady=2)  
  
        row1 = ttk.Frame(st)  
        row1.pack(fill="x", padx=4, pady=2)  
        self.lamp = tk.Canvas(row1, width=20, height=20, highlightthickness=0)    
        self.lamp.pack(side="left", padx=(2, 6))    
        self._lamp_id = self.lamp.create_oval(2, 2, 18, 18, fill="gray", outline="")    
        self.lamp_var = tk.StringVar(value="OFFLINE")  
        ttk.Label(row1, textvariable=self.lamp_var,  
                  font=("Segoe UI", 10, "bold")).pack(side="left")  
        self.st_info_var = tk.StringVar(value="")  
        ttk.Label(row1, textvariable=self.st_info_var,  
                  font=("Consolas", 10)).pack(side="left", padx=12)  
  
        self.prog = ttk.Progressbar(st, mode="determinate", maximum=100)  
        self.prog.pack(fill="x", padx=4, pady=2)  
  
        row3 = ttk.Frame(st)  
        row3.pack(fill="x", padx=4, pady=2)  
        for label, cmd in (("SCHED", "SCHED"), ("STATS", "STATS"),        
                           ("DIAG", "DIAG"), ("DEVICES", "SCAN")):        
            ttk.Button(row3, text=label, width=8,        
                       command=lambda c=cmd: self._send(c)).pack(side="left", padx=2)        
        # TIME — синхронизация RTC платы с часами ПК (SETTIME)  
        ttk.Button(row3, text="SETTIME", width=8,  
                   command=self._sync_time).pack(side="left", padx=2)  
        # STMON — переключатель телеметрии: «STMON*» = включена    
        self.stmon_btn = ttk.Button(row3, text="STMON", width=7,    
                                    command=self._toggle_stmon)    
        self.stmon_btn.pack(side="left", padx=2)    
        # REV — глобальное зеркалирование тонов (GREV): «REV*» = включено (LSB)    
        self.rev_btn = ttk.Button(row3, text="REV", width=6,    
                                  command=self._toggle_rev)    
        self.rev_btn.pack(side="left", padx=2)    
        ttk.Button(row3, text="HELP", width=7,  
                   command=lambda: self._send("HELP")).pack(side="right", padx=2)  

  
        # окно передаваемого текста — накапливает ch=U+XXXX из [ST]    
        txf = ttk.LabelFrame(self, text="Передаётся")    
        txf.pack(fill="x", padx=6, pady=2)  
        self.tx_text_var = tk.StringVar(value="")  
        ttk.Label(txf, textvariable=self.tx_text_var,  
                  font=("Consolas", 14), anchor="w").pack(fill="x", padx=4)  
        self._tx_chars = []          # накопленные символы текущей посылки      
        self._last_idx = None        # последний обработанный sym-индекс      
    
        # панель передачи (фиксированная сетка: 2 строки управления + строка текста)
        tx = ttk.LabelFrame(self, text="Передача (GTX)")    
        tx.pack(fill="x", padx=6, pady=4)  
  
        # --- Строка 0: Мода | Частота | Чекбокс RSID ---
        ttk.Label(tx, text="Мода:").grid(row=0, column=0, sticky="w", pady=(2, 2))    
        self.mode_var = tk.StringVar(value="CW")    
        self.mode_box = ttk.Combobox(tx, textvariable=self.mode_var,    
                                     values=MODES, width=11, state="readonly")    
        self.mode_box.grid(row=0, column=1, padx=(2, 10), pady=(2, 2), sticky="w")    
        self.mode_box.bind("<<ComboboxSelected>>", self._on_mode)    
    
        ttk.Label(tx, text="Частота, Гц:").grid(row=0, column=2, sticky="w", pady=(2, 2))    
        self.freq_var = tk.StringVar(value="14065000")    
        self.freq_ent = ttk.Entry(tx, textvariable=self.freq_var, width=12)    
        self.freq_ent.grid(row=0, column=3, padx=(2, 10), pady=(2, 2), sticky="w")    
        self._entry_menu(self.freq_ent)    

        self.use_rsid_var = tk.BooleanVar(value=False)
        self.use_rsid_chk = ttk.Checkbutton(tx, text="RSID", variable=self.use_rsid_var)
        self.use_rsid_chk.grid(row=0, column=4, columnspan=4, padx=(2, 4), pady=(2, 2), sticky="w")
    
        # --- Строка 1: Параметры выбранной моды (постоянная высота) ---
        self.param_lbl = ttk.Label(tx, text="WPM:")        
        self.param_lbl.grid(row=1, column=0, sticky="w", pady=(2, 4))        
        self.param_var = tk.StringVar(value="20")        
        self.param_ent = ttk.Combobox(tx, textvariable=self.param_var, width=11)    
        self.param_ent.grid(row=1, column=1, padx=(2, 10), pady=(2, 4), sticky="w")    
        self._entry_menu(self.param_ent)      

        # подсказка RSID (или «Параметры: по умолчанию» для безпараметровых мод)
        self.param_tip_lbl = ttk.Label(tx, text="", foreground="gray")      
        self.param_tip_lbl.grid(row=1, column=2, columnspan=6, sticky="w", pady=(2, 4))      
        self.param_ent.bind("<<ComboboxSelected>>", self._on_param)      
        self.param_ent.bind("<KeyRelease>", self._on_param)      
    
        # доп. параметры RTTY (разнос и чекбокс инверсии mark/space)
        self.rtty_shift_lbl = ttk.Label(tx, text="Разнос, Гц:")        
        self.rtty_shift_var = tk.StringVar(value="170")      
        self.rtty_inv_var   = tk.BooleanVar(value=False)
        self.rtty_shift_ent = ttk.Entry(tx, textvariable=self.rtty_shift_var, width=6)        
        self._entry_menu(self.rtty_shift_ent)        
        self.rtty_inv_chk = ttk.Checkbutton(tx, text="Инверсия",      
                                          variable=self.rtty_inv_var)      
  
        # --- Строка 2: Текст и кнопки ---
        ttk.Label(tx, text="Текст:").grid(row=2, column=0, sticky="w", pady=(2, 2))    
        self.text_var = tk.StringVar(value="--- TEST RU0AOG/B ---")  
        self.text_ent = ttk.Entry(tx, textvariable=self.text_var, width=20)          
        self.text_ent.grid(row=2, column=1, columnspan=8, sticky="we", padx=4, pady=(2, 2))               
        self._entry_menu(self.text_ent)      
      
        btn_fr = ttk.Frame(tx)    
        btn_fr.grid(row=2, column=9, sticky="e", padx=4, pady=(2, 2))    
        ttk.Button(btn_fr, text="Передать", command=self._send_gtx).pack(side="left", padx=(0, 4))  
        self.stop_btn = ttk.Button(btn_fr, text="СТОП", command=self._stop_tx)  
        self.stop_btn.pack(side="left")  
  
        for c in range(0, 10):  
            tx.columnconfigure(c, weight=0)  
        tx.columnconfigure(8, weight=1)  

        # инициализировать строку 1 под начальную моду (CW)
        self._on_mode()

  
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
    
        # лог упаковываем ПОСЛЕДНИМ — при нехватке места сжимается первым    
        self.log.pack(fill="both", expand=True, padx=6, pady=4)    
  
    # --- логика ------------------------------------------------------------  
    def _refresh_ports(self):  
        raw_ports = [p.device for p in list_ports.comports()] if list_ports else []  
        ports = [p for p in raw_ports if p.upper() != "COM1"]  
        self.port_box["values"] = ports  
        if ports and self.port_var.get() not in ports:  
            self.port_var.set(ports[0])  
        elif not ports:  
            self.port_var.set("")  
  
    def _cancel_probe(self):
        self._probing = False
        self._probe_ports = []
        if self._probe_job:
            self.after_cancel(self._probe_job)
            self._probe_job = None

    def _connect(self):    
        if self.conn_btn["text"] == "Подключить":    
            port = self.port_var.get().strip()
            if not port or port.upper() == "COM1":
                self._log("подключение к COM1 запрещено или порт не выбран", "sys")
                return
            self.worker.set_port(port)    
        else:    
            self._cancel_probe()
            self.worker.disconnect()    

    def _auto_connect(self):  
        if self.conn_btn["text"] == "Отключить":  
            return                      # уже подключены  
        self._refresh_ports()
        ports = list(self.port_box["values"])  
        if not ports:  
            self._log("автоподключение: подходящие COM-порты (кроме COM1) не найдены", "sys")  
            return  
        self._probe_ports = ports
        self._probing = True
        self._probe_next_port()

    def _probe_next_port(self):
        if self._probe_job:
            self.after_cancel(self._probe_job)
            self._probe_job = None
        if not self._probing:
            return
        if not self._probe_ports:
            self._probing = False
            self._log("автопоиск: маяк RP2040_CW_Beacon не ответил ни на одном порту", "sys")
            self.worker.disconnect()
            return
        port = self._probe_ports.pop(0)
        self.port_var.set(port)
        self._log(f"автопоиск: проверка порта {port}...", "sys")
        self.worker.set_port(port)
        # Ждём валидный ответ (PONG / [ST] / баннер) в течение 2.0 с
        self._probe_job = self.after(2000, self._on_probe_timeout)

    def _on_probe_timeout(self):
        self._probe_job = None
        if not self._probing:
            return
        cur = self.port_var.get()
        self._log(f"автопоиск: {cur} не ответил за 2.0 с, пробуем следующий...", "sys")
        self._probe_next_port()

    def _rtty_rsid_code(self):
        """Определить код RSID по скорости RTTY (39=45.45, 40=50, 41=75, 0=нет в таблице)."""
        raw = self.param_var.get().strip().replace(",", ".")
        try:
            b = round(float(raw or 45.45), 2)
        except ValueError:
            b = 45.45
        if abs(b - 45.45) < 0.5:
            return 39
        if abs(b - 50.0) < 0.5:
            return 40
        if abs(b - 75.0) < 0.5:
            return 41
        return 0

    def _on_param(self, _=None):    
        """Показать расшифровку RSID (для моды RSID и при выборе скорости RTTY)."""    
        mode = self.mode_var.get()
        if mode == "RSID":    
            code = self.param_var.get().strip()    
            self.param_tip_lbl.config(text=RSID_NAMES.get(code, ""))    
        elif mode == "RTTY":
            rc = self._rtty_rsid_code()
            raw = self.param_var.get().strip().replace(",", ".")
            try:
                b = float(raw or 45.45)
            except ValueError:
                b = 45.45
            cur_sh = self.rtty_shift_var.get().strip()
            if cur_sh in ("170", "850", ""):
                self.rtty_shift_var.set("850" if b >= 75.0 else "170")
            self.use_rsid_chk.config(state="normal" if rc > 0 else "disabled")
            if rc == 0:
                self.use_rsid_var.set(False)

    def _on_mode(self, _=None):    
        mode = self.mode_var.get()  
        hint = PARAM_HINT.get(mode, "")    

        # чекбокс RSID доступен только для мод, у которых есть код RSID (и не для самой RSID)
        has_rsid = (mode in MODE_TO_RSID)
        self.use_rsid_chk.config(state="normal" if has_rsid else "disabled")
        if not has_rsid:
            self.use_rsid_var.set(False)

        if mode == "RTTY":          
            self.param_lbl.grid(row=1, column=0, sticky="w", pady=(2, 4))
            self.param_lbl.config(text="Бод:")
            self.param_ent.grid(row=1, column=1, padx=(2, 10), pady=(2, 4), sticky="w")
            self.param_ent.config(state="normal",          
                                  values=("45.45", "50", "75", "100", "110", "150", "300"))            
            self.param_var.set("45.45")
            self.rtty_shift_var.set("170")
            self.param_tip_lbl.grid_remove()
            self.rtty_shift_lbl.grid(row=1, column=2, sticky="w", pady=(2, 4))          
            self.rtty_shift_ent.grid(row=1, column=3, padx=(2, 10), pady=(2, 4), sticky="w")          
            self.rtty_inv_chk.grid(row=1, column=4, columnspan=2, padx=(2, 0), pady=(2, 4), sticky="w")          
            self._on_param()
      
        elif mode in SUBMODE_MAP:
            self.rtty_shift_lbl.grid_remove()
            self.rtty_shift_ent.grid_remove()
            self.rtty_inv_chk.grid_remove()
            self.param_lbl.grid(row=1, column=0, sticky="w", pady=(2, 4))
            self.param_lbl.config(text=hint + ":")
            self.param_ent.grid(row=1, column=1, padx=(2, 10), pady=(2, 4), sticky="w")
            opts = tuple(SUBMODE_MAP[mode].keys())
            self.param_ent.config(state="readonly", values=opts)
            self.param_var.set(SUBMODE_DEFAULTS[mode])
            self.param_tip_lbl.config(text="выбор подрежима (скорость / полоса)")
            self.param_tip_lbl.grid(row=1, column=2, columnspan=6, sticky="w", pady=(2, 4))
        elif hint:                
            self.rtty_shift_lbl.grid_remove()  
            self.rtty_shift_ent.grid_remove()            
            self.rtty_inv_chk.grid_remove()            
            self.param_lbl.grid(row=1, column=0, sticky="w", pady=(2, 4))
            self.param_lbl.config(text=hint + ":")
            self.param_ent.grid(row=1, column=1, padx=(2, 10), pady=(2, 4), sticky="w")
            self.param_ent.config(state="normal", values=(
                CW_WPM_PRESETS if mode == "CW" else
                RSID_PRESETS if mode == "RSID" else ()))
            self.param_var.set({"CW": "20", "RSID": "143"}.get(mode, ""))
            if mode == "RSID":    
                self.param_tip_lbl.grid(row=1, column=2, columnspan=6, sticky="w", pady=(2, 4))    
                self._on_param()    
            else:    
                self.param_tip_lbl.config(text="скорость передачи (5..40 WPM)")
                self.param_tip_lbl.grid(row=1, column=2, columnspan=6, sticky="w", pady=(2, 4))
        else:
            # безпараметровая мода: оставляем строку 1 видимой с подписью-заглушкой
            self.rtty_shift_lbl.grid_remove()  
            self.rtty_shift_ent.grid_remove()            
            self.rtty_inv_chk.grid_remove()            
            self.param_lbl.grid_remove()
            self.param_ent.grid_remove()
            self.param_tip_lbl.config(text="Параметры: по умолчанию")
            self.param_tip_lbl.grid(row=1, column=0, columnspan=8, sticky="w", pady=(2, 4))


    def _toggle_stmon(self):      
        self._stmon_on = not self._stmon_on      
        self._send("STMON 1" if self._stmon_on else "STMON 0")      
        self.stmon_btn.config(text="STMON*" if self._stmon_on else "STMON")      

    def _toggle_rev(self):      
        self._rev_on = not self._rev_on      
        self._send("GREV 1" if self._rev_on else "GREV 0")      
        self.rev_btn.config(text="REV*" if self._rev_on else "REV")      
  
    def _sync_time(self):  
        """TIME: записать в RTC платы время ПК.  
        SETTIME YYYY-MM-DD HH:MM:SS DOW; DOW 1=Пн..7=Вс = isoweekday()."""  
        import datetime  
        now = datetime.datetime.now()  
        self._send(now.strftime("SETTIME %Y-%m-%d %H:%M:%S ") + str(now.isoweekday()))  

    def _send(self, cmd):  
        cmd = (cmd or "").strip()  
        if not cmd:  
            return  
        self.tx_q.put(cmd)    
        if cmd != "PING":                   # heartbeat — не засорять лог    
            self._log(">> " + cmd, "tx")    
        self.cmd_var.set("")    
  
    def _cancel_pending_gtx(self):
        self._pending_gtx = None
        self._rsid_seen_tx = False
        if self._pending_job:
            self.after_cancel(self._pending_job)
            self._pending_job = None

    def _stop_tx(self):
        self._cancel_pending_gtx()
        self._send("TXSTOP")

    def _send_gtx(self):  
        self._cancel_pending_gtx()
        mode = self.mode_var.get()  
        freq = self.freq_var.get().strip()  
        param = self.param_var.get().strip()  
        text = self.text_var.get()  
        if not freq.isdigit():  
            self._log("!! частота должна быть в Гц", "sys")  
            return  
        if freq != self._beacon_freq:  
            self._beacon_freq = freq  
            self._send(f"GFREQ {freq}")  
        if mode == "RTTY":  
            try:  
                baud = int(round(float(self.param_var.get().strip().replace(",", ".")) * 100))  
            except ValueError:  
                baud = 4545  
            try:    
                shift = abs(int(self.rtty_shift_var.get().strip()))    
            except ValueError:    
                shift = 170    
            if self.rtty_inv_var.get():    
                shift = -shift    
            main_cmd = f"RTTYTX {freq} {baud} {shift} {text}"
        else:
            parts = ["GTX", mode, freq]
            if mode in SUBMODE_MAP:
                sub_entry = SUBMODE_MAP[mode].get(param)
                if sub_entry:
                    parts.append(str(sub_entry[0]))
            elif PARAM_HINT.get(mode) and param:
                try:
                    param = str(int(float(param)))
                except ValueError:
                    param = ""
                if param:
                    parts.append(param)
            if text:
                parts.append(text)
            main_cmd = " ".join(parts)

        # Если стоит галочка RSID — сначала шлём RSID-маркер, а main_cmd ставим в очередь
        rsid_code = 0
        if self.use_rsid_var.get() and mode in MODE_TO_RSID:
            rsid_code = MODE_TO_RSID[mode]
            if mode in SUBMODE_MAP:
                sub_entry = SUBMODE_MAP[mode].get(self.param_var.get().strip())
                if sub_entry:
                    rsid_code = sub_entry[1]
            elif mode == "RTTY":
                rsid_code = self._rtty_rsid_code()

        if rsid_code > 0:
            self._pending_gtx = main_cmd
            self._rsid_seen_tx = False
            self._send(f"GTX RSID {freq} {rsid_code}")
        else:
            self._send(main_cmd)
  
    def _drain_queue(self):  
        try:  
            while True:  
                kind, text = self.ui_q.get_nowait()  
                if kind == "rx":  
                    ms = list(ST_RE.finditer(text))  # в строке может быть >1 [ST]  
                    if ms:  
                        if self._probing:
                            self._confirm_probed_port()
                        for m in ms:  
                            self._update_status(m)  
                        self._log(text, "st")        # [ST]-строки — в лог зелёным  
                        continue  
                    if text.strip() == "PONG":      # ответ на heartbeat — не в лог  
                        if self._probing:
                            self._confirm_probed_port()
                        self._on_pong()  
                        continue  
                    if re.search(r">>\s*PING\s*$", text):  
                        continue  
                    mver = re.search(r"RP2040_CW_Beacon\s+(\S+)\s+\((\d{4}-\d{2}-\d{2})\)", text)  
                    if mver:  
                        if self._probing:
                            self._confirm_probed_port()
                        self.title(f"RP2040 Beacon Panel — v{mver.group(1)} ({mver.group(2)})")  
                    mrev = re.match(r"^GREV=([01])$", text.strip())  
                    if mrev:  
                        self._rev_on = (mrev.group(1) == "1")  
                        self.rev_btn.config(text="REV*" if self._rev_on else "REV")  
                    mfreq = re.match(r"^GFREQ=(\d+)$", text.strip())  
                    if mfreq:  
                        self._beacon_freq = mfreq.group(1)  
                        self.freq_var.set(self._beacon_freq)  
                    self._log(text)  
                elif kind == "conn":            
                    self.status_var.set(f" подключено: {text}")            
                    self.conn_btn.config(text="Отключить")      
                    self._port = text  
                    # дренируем накопленные PING — после реконнекта не уйдут пачкой  
                    while not self.tx_q.empty():  
                        try: self.tx_q.get_nowait()  
                        except queue.Empty: break  
                    self.tx_q.put("STMON 1")   # телеметрия — автоматически            
                    self._stmon_on = True    
                    self.stmon_btn.config(text="STMON*")    
                    self.tx_q.put("GREV")      # запросить текущее состояние [REVERSE] из SET.TXT  
                    self.tx_q.put("GFREQ")     # запросить сохранённую частоту [FREQ_PANEL] из SET.TXT  

                    if self._probing:
                        # Во время автопоиска сразу шлём PING для быстрой проверки ответа
                        self._set_lamp("#ffd977", "PROBING")
                        self.st_info_var.set("проверка...")
                        self.tx_q.put("PING")
                    else:
                        self._set_lamp("#00dd00", "READY")    
                        self.st_info_var.set("IDLE")        
                    # heartbeat: grace-период до первого PONG, запуск цикла    
                    self._last_pong = time.monotonic()    
                    if self._hb_job is None:    
                        self._hb_job = self.after(HB_PERIOD_MS, self._heartbeat)    

                elif kind == "disc":  
                    self.status_var.set(" нет соединения")  
                    self.title("RP2040 Beacon Panel")  
                    self.conn_btn.config(text="Подключить")    
                    self._set_lamp("#808080", "OFFLINE")    
                    self.st_info_var.set("")      
                    self.prog["value"] = 0      
                    self._last_idx = None   # новая посылка после реконнекта — с чистого индекса    
                    self._last_pong = None  # остановить heartbeat          
                    self._st_state = None        
                    self._stmon_on = False   # после реконнекта STMON в прошивке выкл    
                    self.stmon_btn.config(text="STMON")    
                    self._rev_on = False    
                    self.rev_btn.config(text="REV")    
                    self._beacon_freq = None    
                    self._cancel_pending_gtx()    

                    if self._flash_job:     # вспышка не должна вернуть цвет поверх OFFLINE    

                        self.after_cancel(self._flash_job)    
                        self._flash_job = None    
                    self._prog_stop()    
                else:  
                    self._log(text, "sys")  
        except queue.Empty:  
            pass  
        self.after(50, self._drain_queue)  

    def _confirm_probed_port(self):
        port = self.port_var.get()
        self._cancel_probe()
        self._log(f"автопоиск: маяк подтверждён на {port}", "sys")
        self._set_lamp("#00dd00", "READY")
        self.st_info_var.set("IDLE")

    def _set_lamp(self, color, name):    
        """Базовый цвет лампы + подпись (вспышка вернётся к color)."""    
        self._lamp_color = color    
        self.lamp.itemconfig(self._lamp_id, fill=color)    
        self.lamp_var.set(name)    
    
    def _heartbeat(self):    
        """Раз в секунду: PING + проверка таймаута PONG."""    
        self._hb_job = None    
        if self._last_pong is None:    
            return                          # порт закрыт — цикл остановлен    
        self.tx_q.put("PING")               # эхо >>PING фильтруется в _drain_queue    
        if time.monotonic() - self._last_pong > HB_TIMEOUT_S:      
            self._set_lamp("#808080", "NO LINK")      
            self.status_var.set(" нет ответа от маяка")      
            self._st_state = None   # вспышки после восстановления — зелёные      
        self._hb_job = self.after(HB_PERIOD_MS, self._heartbeat)    
    
    def _on_pong(self):    
        """PONG: метка времени + короткая вспышка лампы."""    
        self._last_pong = time.monotonic()    
        if self._lamp_color == "#808080":   # был NO LINK/OFFLINE — восстановить      
            self._set_lamp("#00dd00", "READY")      
            self.status_var.set(f" подключено: {getattr(self, '_port', '')}")      
        # вспышка: ярко-красная на передаче, ярко-зелёная в остальных    
        flash = "#a51313" if self._st_state == 7 else "#7fff7f"    
        self.lamp.itemconfig(self._lamp_id, fill=flash)    
        if self._flash_job:    
            self.after_cancel(self._flash_job)    
        self._flash_job = self.after(HB_FLASH_MS,    
            lambda: self.lamp.itemconfig(self._lamp_id, fill=self._lamp_color))    
    
    def _prog_stop(self):    
        if self._prog_job:    
            self.after_cancel(self._prog_job)    
            self._prog_job = None    

    def _update_status(self, m):    
        st = int(m.group(1))    
        name = STATE_NAMES.get(st, f"ST{st}")    
        mode = m.group(2) or "-"    
        # ключ: репорты mode=KEY без freq/sym/ch — лампа + короткий статус    
        if mode == "KEY":    
            if st == 7:    
                self._st_state = 7    
                self._set_lamp("#ff3131", "ON AIR")    
                self.status_var.set(" TX_ACTIVE  mode=KEY (ключ)")    
                self.st_info_var.set("KEY")    
            else:    
                self._st_state = st    
                self.prog["value"] = 0    
                self._set_lamp("#00dd00", "READY")    
                self.status_var.set(f" {name}  mode=KEY")    
                self.st_info_var.set(name)    
            return    
        freq = m.group(3) or "-"  
        idx, total = m.group(4), m.group(5)  
        ch = m.group(6)  
        sym = ""  
        if ch:  
            cp = int(ch, 16)  
            sym = f" '{chr(cp)}'" if 0x20 <= cp < 0x7F or 0x400 <= cp <= 0x4FF else ""  
        prog = f" sym={idx}/{total}" if idx else ""        
        self.status_var.set(f" {name}  mode={mode}  freq={freq}{prog}{sym}")  
        # лампа + строка состояния + прогресс-бар  
        lamp = {2: ("#00dd00", "READY"), 6: ("#ffd977", "PREPARE"),    
                7: ("#ff3131", "ON AIR"), 8: ("#ffd977", "STOPPING")}    
        color, lname = lamp.get(st, ("gray", name))    
        self._set_lamp(color, lname)    
        self._st_state = st          # для цвета вспышки PONG    
        freq_s = f"{int(freq):,}".replace(",", " ") if freq.isdigit() else freq    
        self.st_info_var.set(f"{mode}  {freq_s} Гц{prog}{sym}"    
                             if mode != "-" else name)    
        if idx and total and int(total) > 0:      
            self.prog.config(maximum=int(total))      
            self.prog["value"] = int(idx)    # бар — только по факту [ST], как в CW  
            self._prog_idx = int(idx)      
            self._prog_total = int(total)      
            self._prog_frac = 0.0      
            self._prog_stop()                # интерполяция отключена для всех мод  
        else:      
            self.prog["value"] = 0      
            self._prog_stop()      
        # Двухступенчатая передача: после окончания RSID (state=7 -> state=2) запускаем основную моду
        if self._pending_gtx:
            if mode == "RSID" and st in (6, 7, 8):
                self._rsid_seen_tx = True
            elif st == 2 and self._rsid_seen_tx:
                cmd_to_send = self._pending_gtx
                self._cancel_pending_gtx()
                # Пауза 2000 мс (2 сек) перед стартом основной моды
                self._pending_job = self.after(2000, lambda c=cmd_to_send: self._send(c))

        # окно «Передаётся»: сброс на TX_PREPARE, накопление по смене idx    
        if st == 6:                              # TX_PREPARE — новая посылка    
            self._tx_chars = []    
            self._last_idx = None    
            self.tx_text_var.set("")    
        elif st == 7 and ch and idx is not None and idx != self._last_idx:  
            cp = int(ch, 16)  
            if cp == 0:  
                return                       # ch=U+0000 — символ ещё не назначен,  
                                             # idx НЕ запоминаем: реальный символ  
                                             # придёт с тем же idx  
            c = chr(cp) if 0x20 <= cp < 0x7F or 0x400 <= cp <= 0x4FF else "·"  
            self._tx_chars.append(c)  
            self.tx_text_var.set("".join(self._tx_chars))  
            self._last_idx = idx  

    def _log_select_all(self, _=None):  
        self.log.tag_add("sel", "1.0", "end")  
        return "break"  
  
    def _log_copy_all(self):  
        self.log.tag_add("sel", "1.0", "end")  
        self.log.event_generate("<<Copy>>")  
  
    def _log_clear(self):    
        self.log.delete("1.0", "end")    
        self._tx_chars = []    
        self._last_idx = None    
        self.tx_text_var.set("")    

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
        self.log.insert("end", text + "\n", tag)    
        # держим не более ~5000 строк — обрезаем старые    
        if int(self.log.index("end-1c").split(".")[0]) > 5000:    
            self.log.delete("1.0", "1000.0")    
        self.log.see("end")    
  
    def _on_close(self):  
        self.worker.stop()  
        self.destroy()  
  
  
if __name__ == "__main__":  
    BeaconPanel().mainloop()

