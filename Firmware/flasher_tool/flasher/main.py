import json
import re
import shutil
import sys
import time
import threading
from pathlib import Path
from typing import Optional
import tkinter as tk
from tkinter import ttk, scrolledtext

import serial.tools.list_ports
from PIL import Image, ImageTk

from detector import (
    Board, find_all_board_ports, board_from_vid_pid,
    is_ambiguous_native_usb, is_sensorboard_app_port,
    identify_native_usb, BoardDetectionError,
)
from flasher import (
    flash_board, has_firmware_flashed, missing_files, read_device_serial,
    serial_to_write, write_initial_ota_data, MB_FOLDER_BY_HW,
)
from updater import (
    download_latest, fetch_latest_release, get_local_release, OPTIONAL_RELEASE_FOLDERS,
    pinned_folders, PIN_MARKER,
)

HOTPLUG_POLL_S = 0.5
POST_FLASH_COOLDOWN_S = 8
SLOT_CLEAR_DELAY_S = 5
SLOT_CONSOLE_LINES = 4
LEFT_COLUMN_W = 520     # logo, estado, binarios locales y registro general
LEFT_COLUMN_MIN_W = 280 # the sash cannot squeeze either column below these
RIGHT_COLUMN_MIN_W = 400
LOG_LINES = 10          # minimum height of the shared log; it grows to fill the column
WINDOW_W = 1140
WINDOW_H = 640           # room for the release line and download button
NUM_SLOTS = 3
WIFI_SLOTS = 8
WIFI_SCAN_INTERVAL_S = 5

# Artefactos que PlatformIO deja en .pio/build/<env>/ con nombre ya generico.
# spiffs.bin solo aparece si alguien ha corrido `pio run -t buildfs`, asi que
# es opcional y se avisa cuando falta. ota_data_initial.bin no lo genera
# PlatformIO en ninguno de los dos proyectos: se escribe aparte, ver
# _write_initial_ota_data.
# spiffs.bin ya no esta: el HMI no flashea imagen del sistema de archivos
# porque nadie la lee (ver _BOARD_FILES en flasher.py). Copiarla aqui solo
# servia para dejar en data/firmware/ un fichero de 6 MB que no se escribe.
PIO_ARTIFACTS = ('firmware.bin', 'bootloader.bin', 'partitions.bin')

# Sufijo de los entornos de build que NUNCA se empaquetan en el flasher.
#
# Su firmware.bin lleva ONOMONDO_API_KEY dentro -- la activacion de SIM del
# test de fabrica sim_act, ver
# motherBoard/src/modules/factory_test/ftest_sim_activation.h -- y esa clave
# controla TODAS las SIM de la organizacion. data/firmware/ acaba como asset de
# GitHub Releases, y el repo es publico.
#
# El filtro es explicito y no confia en el orden: _pio_env_sort_key saca
# [Vv](\d+) del nombre del entorno, asi que "IncuNest_V18_factory" tambien
# puntua 18 y el desempate era el mtime. Es decir, se copiaba el que se hubiera
# compilado mas tarde: una moneda al aire con una credencial de flota en juego.
FACTORY_ENV_SUFFIX = '_factory'

# Sufijo de los entornos de banco (IncuNest_V19_bench): logs de informacion y
# consola de banco por J1 (FTEST, LOAD, FANMAX...). Tampoco se empaquetan nunca.
BENCH_ENV_SUFFIX = '_bench'
_EXCLUDED_ENV_SUFFIXES = (FACTORY_ENV_SUFFIX, BENCH_ENV_SUFFIX)


def _env_hw(name: str) -> int:
    m = re.search(r'[Vv](\d+)', name)
    return int(m.group(1)) if m else -1


def _pio_env_sort_key(p: Path) -> tuple:
    # Prefer higher version number (e.g. V17 > V16); mtime as tiebreaker.
    return (_env_hw(p.parent.name), p.stat().st_mtime)


def pick_pio_env_dir(pio_dir: Path, pinned_env: Optional[str] = None,
                     hw: Optional[int] = None) -> Optional[Path]:
    """Directorio .pio/build/<env>/ del que copiar los artefactos.

    Prefiere la revision de hardware mas alta y, a igualdad, el build mas
    reciente. Descarta los entornos de fabrica (FACTORY_ENV_SUFFIX) y de banco
    (BENCH_ENV_SUFFIX).

    Con hw solo valen los entornos de ESA revision (IncuNest_V18 para hw=18):
    cada revision de motherBoard tiene su carpeta en data/firmware/ y "la mas
    alta" metia la V19 en la de la V18. Sin entorno de esa revision devuelve
    None, nunca otro.

    Con pinned_env se copia exactamente ese entorno, sea cual sea su sufijo:
    es como se refrescan unos binarios de fabrica sin volver al de
    distribucion por el camino. Si ese entorno no esta compilado devuelve None
    en vez de caer al de distribucion, porque ese silencio es justo el fallo
    que el ancla quiere evitar.
    """
    if pinned_env:
        env_dir = pio_dir / pinned_env
        return env_dir if (env_dir / 'firmware.bin').is_file() else None
    candidates = [
        p for p in pio_dir.glob('*/firmware.bin')
        if not p.parent.name.endswith(_EXCLUDED_ENV_SUFFIXES)
        and (hw is None or _env_hw(p.parent.name) == hw)
    ]
    if not candidates:
        return None
    return sorted(candidates, key=_pio_env_sort_key, reverse=True)[0].parent




def get_firmware_base() -> Path:
    if getattr(sys, 'frozen', False):
        beside = Path(sys.executable).parent / 'data' / 'firmware'
        bundled = get_asset_path('data', 'firmware')
        # El .exe INTERNO lleva el firmware dentro (build_interno.py); una
        # carpeta data/ junto al ejecutable sigue mandando.
        return bundled if bundled.is_dir() and not beside.is_dir() else beside
    return Path(__file__).parent.parent / 'data' / 'firmware'


def firmware_is_bundled() -> bool:
    """True in the INTERNO .exe, which carries its firmware inside.

    That firmware is built with the real credentials and must never be replaced
    by the one of the public release, which only has the placeholder ones.
    """
    return (getattr(sys, 'frozen', False)
            and get_firmware_base() == get_asset_path('data', 'firmware'))


def get_asset_path(*parts: str) -> Path:
    """Ruta de un asset empaquetado, tanto congelado (PyInstaller) como en fuente."""
    if getattr(sys, 'frozen', False):
        return Path(getattr(sys, '_MEIPASS', '')).joinpath(*parts)
    return Path(__file__).parent.joinpath(*parts)


def get_logo_path() -> Path:
    return get_asset_path('logo', 'IncuNest_logo.png')


def get_icon_path() -> Path:
    """Icono de ventana/barra de tareas. El .ico lleva 16..256 px; ver logo/make_icon.py."""
    return get_asset_path('logo', 'IncuNest_icon.ico')


def apply_window_icon(root: tk.Tk) -> None:
    """Pone el icono de IncuNest en la ventana, la barra de tareas y los dialogos.

    En Windows el .ico multiresolucion es el que da un icono nitido en la barra
    de tareas; en el resto de plataformas Tk solo acepta el PNG via iconphoto.
    `default=True` hace que lo hereden los Toplevel (dialogo de numero de serie,
    updater), asi que no hay que repetirlo en cada uno.
    """
    ico = get_icon_path()
    if sys.platform.startswith('win') and not getattr(sys, 'frozen', False):
        # Sin esto, ejecutando desde fuente la barra de tareas agrupa la ventana
        # bajo python.exe y pinta su icono. El .exe congelado ya trae el suyo.
        try:
            import ctypes
            ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID(
                'medicalopenworld.incunest.flasher')
        except Exception:
            pass
    if sys.platform.startswith('win') and ico.exists():
        try:
            root.iconbitmap(default=str(ico))
            return
        except tk.TclError:
            pass  # Tk sin soporte de .ico: cae al PNG
    png = get_asset_path('logo', 'IncuNest_icon.png')
    if png.exists():
        try:
            root._icon_img = ImageTk.PhotoImage(Image.open(png))  # evita el GC
            root.iconphoto(True, root._icon_img)
        except Exception:
            pass  # sin icono no se rompe nada; el logo de la columna sigue ahi


def load_config() -> dict:
    if getattr(sys, 'frozen', False):
        path = Path(sys.executable).parent / 'flasher_config.json'
        if not path.exists():
            path = get_asset_path('flasher_config.json')
    else:
        path = Path(__file__).parent.parent / 'flasher_config.json'
    if not path.exists():
        return {}
    try:
        return json.loads(path.read_text(encoding='utf-8'))
    except Exception:
        return {}


class _Slot:
    """One device flash slot: board label + progress bar + status line."""

    def __init__(self, parent: tk.Widget, index: int, style_name: str) -> None:
        self.port: Optional[str] = None
        self.board: Optional[Board] = None
        self._indeterminate = False
        self._start_time: Optional[float] = None
        self._status_override: Optional[str] = None  # overrides tick default text

        self._frame = tk.LabelFrame(
            parent, text=f"Slot {index + 1}",
            padx=8, pady=4, font=('', 9, 'bold'),
        )
        self._frame.pack(fill='x', padx=4, pady=4)

        self._title = tk.Label(
            self._frame, text="—  Esperando dispositivo…",
            anchor='w', fg='#9E9E9E',
        )
        self._title.pack(fill='x')

        self._progress_var = tk.DoubleVar()
        self._bar = ttk.Progressbar(
            self._frame, variable=self._progress_var, maximum=100,
            style=style_name,
        )
        self._bar.pack(fill='x', pady=(4, 2))

        self._status = tk.Label(self._frame, text="", anchor='w', fg='#9E9E9E')
        self._status.pack(fill='x')

        # Per-slot console: esptool output and this device's lifecycle
        # messages land here, so parallel flashes don't interleave in the
        # shared timeline log at the bottom of the window.
        self._console = scrolledtext.ScrolledText(
            self._frame, height=SLOT_CONSOLE_LINES, state='disabled',
            font=('Courier', 8), wrap='word', bg='#FAFAFA',
        )
        self._console.pack(fill='x', pady=(4, 0))
        self._console.tag_config('success', foreground='#2E7D32')
        self._console.tag_config('error',   foreground='#C62828')
        self._console.tag_config('info',    foreground='#1565C0')

    @property
    def is_free(self) -> bool:
        return self.port is None

    def log(self, msg: str, tag: str = '') -> None:
        self._console.configure(state='normal')
        self._console.insert('end', msg.strip() + '\n', tag)
        self._console.see('end')
        self._console.configure(state='disabled')

    def clear_log(self) -> None:
        self._console.configure(state='normal')
        self._console.delete('1.0', 'end')
        self._console.configure(state='disabled')

    @property
    def is_identifying(self) -> bool:
        """Reserved for a port whose board type is still being probed."""
        return self.port is not None and self.board is None

    def assign_pending(self, port: str) -> None:
        """Reserve the slot for `port` while the flash-size probe decides which board it is.

        Shows activity right away — the probe blocks for several seconds and
        before this the UI stayed completely silent during that window.
        """
        self.port = port
        self.board = None
        self._start_time = time.time()
        self.clear_log()
        self._title.configure(text=f"Identificando placa…  ·  {port}", fg='#000000')
        self._progress_var.set(0)
        self._bar.configure(mode='indeterminate')
        self._bar.start(12)
        self._indeterminate = True
        self.set_status('🔍  Leyendo tamaño de flash (motherBoard / SensorBoard)…')

    def assign(self, port: str, board: Board) -> None:
        self.port = port
        self.board = board
        self._status_override = None
        if self._start_time is None:
            # Fresh assignment; a promotion from assign_pending() keeps its
            # clock and its console.
            self._start_time = time.time()
            self.clear_log()
        self._title.configure(text=f"{board.value}  ·  {port}", fg='#000000')
        self._progress_var.set(0)
        if not self._indeterminate:
            self._bar.configure(mode='indeterminate')
            self._bar.start(12)
            self._indeterminate = True
        self._status.configure(text=f"⚡  Iniciando…  {self._elapsed()}", fg='#E65100')

    def set_status(self, text: str) -> None:
        """Set a persistent status override shown by tick() instead of 'Iniciando…'."""
        self._status_override = text
        self._status.configure(text=text, fg='#E65100')

    def tick(self) -> bool:
        """Refresh elapsed time while in indeterminate phase. Returns True if still active."""
        if self._start_time is None or not self._indeterminate:
            return False
        if self._status_override:
            self._status.configure(
                text=f"{self._status_override}  {self._elapsed()}", fg='#E65100',
            )
        else:
            self._status.configure(
                text=f"⚡  Iniciando…  {self._elapsed()}",
                fg='#E65100',
            )
        return True

    def update_progress(self, pct: Optional[int]) -> None:
        if pct is None:
            return
        if self._indeterminate:
            self._bar.stop()
            self._bar.configure(mode='determinate')
            self._indeterminate = False
        self._progress_var.set(pct)
        self._status.configure(text=f"⚡  Flasheando…  {pct}%  ({self._elapsed()})", fg='#E65100')

    def set_done(self) -> None:
        self._stop_indeterminate()
        self._progress_var.set(100)
        self._title.configure(fg='#2E7D32')
        self._status.configure(text=f"✅  Completado en {self._elapsed()}", fg='#2E7D32')

    def set_error(self) -> None:
        self._stop_indeterminate()
        self._title.configure(fg='#C62828')
        self._status.configure(text=f"❌  Error ({self._elapsed()}) — revisa la consola", fg='#C62828')

    def reset(self) -> None:
        self._stop_indeterminate()
        self.port = None
        self.board = None
        self._start_time = None
        self._status_override = None
        self._title.configure(text="—  Esperando dispositivo…", fg='#9E9E9E')
        self._progress_var.set(0)
        self._status.configure(text="", fg='#9E9E9E')

    def _elapsed(self) -> str:
        if self._start_time is None:
            return '0s'
        s = int(time.time() - self._start_time)
        return f'{s}s' if s < 60 else f'{s // 60}m{s % 60:02d}s'

    def _stop_indeterminate(self) -> None:
        if self._indeterminate:
            self._bar.stop()
            self._bar.configure(mode='determinate')
            self._indeterminate = False


class _SerialNumberDialog:
    """Modal dialog that asks for a serial number (0-9999) before flashing a motherBoard."""

    def __init__(self, parent: tk.Tk, port: str,
                 current: Optional[int] = None) -> None:
        self.result: Optional[int] = None
        self.current = current

        top = tk.Toplevel(parent)
        top.title("Número de serie")
        top.resizable(False, False)
        top.transient(parent)
        top.grab_set()

        tk.Label(top, text=f"motherBoard detectada en {port}.",
                 font=('', 10, 'bold')).pack(padx=24, pady=(18, 4))
        tk.Label(top, text="Introduce el número de serie:").pack(padx=24)

        vcmd = (top.register(self._validate), '%P')
        # Precargado con el serial que la placa ya tiene: aceptar sin tocarlo
        # deja la NVS intacta, que es lo que hay que hacer al reflashear una
        # unidad ya provisionada.
        self._var = tk.StringVar(value='' if current is None else str(current))
        entry = tk.Entry(top, textvariable=self._var, width=10,
                         validate='key', validatecommand=vcmd,
                         font=('', 16), justify='center')
        entry.pack(padx=24, pady=8)
        tk.Label(top, text="(0 – 9999)", fg='#757575').pack()

        if current is None:
            tk.Label(
                top,
                text="La placa no tiene serial (o no se ha podido leer).\n"
                     "Se escribirá la NVS: si el equipo ya estaba dado de alta,\n"
                     "perderá el token de ThingsBoard y el WiFi guardado.",
                fg='#C62828', font=('', 8), justify='center',
            ).pack(padx=16, pady=(4, 0))
        else:
            tk.Label(
                top,
                text=f"La placa ya tiene el serial {current}.\n"
                     "Acéptalo sin cambiarlo y se conservan el token de\n"
                     "ThingsBoard y las credenciales WiFi. Cambiarlo las borra.",
                fg='#2E7D32', font=('', 8), justify='center',
            ).pack(padx=16, pady=(4, 0))

        btn_frame = tk.Frame(top)
        btn_frame.pack(padx=24, pady=(12, 18))
        tk.Button(btn_frame, text="Cancelar", width=10,
                  command=top.destroy).pack(side='left', padx=4)
        self._ok_btn = tk.Button(btn_frame, text="Aceptar", width=10,
                                 command=self._on_ok,
                                 bg='#1565C0', fg='white', font=('', 9, 'bold'))
        self._ok_btn.pack(side='left', padx=4)

        entry.focus_set()
        top.bind('<Return>', lambda _: self._on_ok())
        top.bind('<Escape>', lambda _: top.destroy())

        parent.update_idletasks()
        x = parent.winfo_rootx() + (parent.winfo_width()  - 340) // 2
        y = parent.winfo_rooty() + (parent.winfo_height() - 270) // 2
        top.geometry(f"340x265+{x}+{y}")

        self._top = top
        parent.wait_window(top)

    @staticmethod
    def _validate(value: str) -> bool:
        if value == '':
            return True
        if not value.isdigit():
            return False
        return len(value) <= 4 and int(value) <= 9999

    def _on_ok(self) -> None:
        val = self._var.get().strip()
        if val == '' or not val.isdigit():
            return
        n = int(val)
        if 0 <= n <= 9999:
            self.result = n
            self._top.destroy()


class _WifiDeviceSlot:
    """Compact two-line device card in the WiFi tab."""

    _STATE_EMPTY = 'empty'
    _STATE_AVAILABLE = 'available'
    _STATE_FLASHING = 'flashing'
    _STATE_DONE = 'done'
    _STATE_ERROR = 'error'

    def __init__(self, parent: tk.Widget, style_name: str, flash_cb) -> None:
        self._wb = None
        self._flash_cb = flash_cb
        self._state = self._STATE_EMPTY
        self._indeterminate = False

        row = tk.Frame(parent, relief='groove', bd=1)
        row.pack(fill='x', padx=8, pady=1)

        info = tk.Frame(row)
        info.pack(side='left', fill='both', expand=True, padx=6, pady=2)

        # Line 1: board + IP
        self._title = tk.Label(info, text="—  Sin dispositivo",
                               anchor='w', fg='#BDBDBD', font=('', 9))
        self._title.pack(fill='x')

        # Line 2: SN + FW + status (all in one compact label)
        self._detail = tk.Label(info, text='', anchor='w',
                                fg='#9E9E9E', font=('', 8))
        self._detail.pack(fill='x')

        # Progress bar — only packed when flashing
        self._bar_var = tk.DoubleVar()
        self._bar = ttk.Progressbar(info, variable=self._bar_var,
                                    maximum=100, style=style_name, length=1)
        self._bar_visible = False

        self._flash_btn = tk.Button(
            row, text="⚡", font=('', 9), width=3,
            bg='#1565C0', fg='white',
            command=self._on_flash_clicked,
            state='disabled',
        )
        self._flash_btn.pack(side='right', padx=4, pady=4)

    # ------------------------------------------------------------------ #

    @property
    def wb(self):
        return self._wb

    @property
    def is_busy(self) -> bool:
        return self._state == self._STATE_FLASHING

    def assign(self, wb) -> None:
        self._wb = wb
        self._state = self._STATE_AVAILABLE
        sn_str = f"SN:{wb.sn}  " if wb.sn is not None else ""
        rev = f" V{wb.hw}" if getattr(wb, 'hw', None) else ''
        self._title.configure(text=f"{wb.board.value}{rev}  ·  {wb.ip}", fg='#212121')
        self._detail.configure(text=f"{sn_str}FW {wb.fw_version}  |  Disponible",
                               fg='#2E7D32')
        self._flash_btn.configure(state='normal')
        self._hide_bar()

    def clear(self) -> None:
        self._stop_bar()
        self._wb = None
        self._state = self._STATE_EMPTY
        self._title.configure(text="—  Sin dispositivo", fg='#BDBDBD')
        self._detail.configure(text='', fg='#9E9E9E')
        self._flash_btn.configure(state='disabled')
        self._hide_bar()

    def set_flashing(self) -> None:
        self._state = self._STATE_FLASHING
        self._flash_btn.configure(state='disabled')
        self._show_bar()
        self._bar.configure(mode='indeterminate')
        self._bar.start(12)
        self._indeterminate = True
        self._detail.configure(text="⚡ Conectando…", fg='#E65100')

    def update_progress(self, pct: Optional[int]) -> None:
        if pct is None:
            return
        if self._indeterminate:
            self._bar.stop()
            self._bar.configure(mode='determinate')
            self._indeterminate = False
        self._bar_var.set(pct)
        self._detail.configure(text=f"⚡ Flasheando… {pct}%", fg='#E65100')

    def set_done(self) -> None:
        self._stop_bar()
        self._state = self._STATE_DONE
        self._bar_var.set(100)
        sn_str = f"SN:{self._wb.sn}  " if self._wb and self._wb.sn is not None else ""
        fw = self._wb.fw_version if self._wb else ''
        self._detail.configure(text=f"{sn_str}FW {fw}  |  ✅ Completado", fg='#2E7D32')

    def set_error(self) -> None:
        self._stop_bar()
        self._state = self._STATE_ERROR
        sn_str = f"SN:{self._wb.sn}  " if self._wb and self._wb.sn is not None else ""
        fw = self._wb.fw_version if self._wb else ''
        self._detail.configure(text=f"{sn_str}FW {fw}  |  ❌ Error", fg='#C62828')
        self._flash_btn.configure(state='normal')

    # ------------------------------------------------------------------ #

    def _on_flash_clicked(self) -> None:
        if self._wb:
            self._flash_cb(self._wb)

    def _show_bar(self) -> None:
        if not self._bar_visible:
            self._bar.pack(fill='x')
            self._bar_visible = True

    def _hide_bar(self) -> None:
        if self._bar_visible:
            self._bar.pack_forget()
            self._bar_visible = False

    def _stop_bar(self) -> None:
        if self._indeterminate:
            self._bar.stop()
            self._bar.configure(mode='determinate')
            self._indeterminate = False


class _WifiTab:
    """WiFi OTA tab: 8 device slots with auto-scan and per-device flash."""

    def __init__(self, parent: tk.Widget, root: tk.Tk, log_cb, firmware_base: Path,
                 is_blocked_cb=None) -> None:
        self._root = root
        self._log_cb = log_cb
        # True while data/firmware/ is being rewritten by a release download.
        self._is_blocked_cb = is_blocked_cb or (lambda: False)
        self._firmware_base = firmware_base
        self._slots: list[_WifiDeviceSlot] = []
        self._flash_queue: list = []
        self._flashing = False
        self._scanning = False
        self._auto_scan_id = None

        # ── Control row ──────────────────────────────────────────────── #
        ctrl = tk.Frame(parent)
        ctrl.pack(fill='x', padx=8, pady=(8, 4))

        if sys.platform == 'win32':
            from hotspot import is_supported, HOTSPOT_SSID
            self._hotspot_btn = tk.Button(
                ctrl, text=f"📡 {HOTSPOT_SSID}",
                font=('', 9), bg='#37474F', fg='white',
                command=self._on_hotspot_clicked,
                state='normal' if is_supported() else 'disabled',
            )
            self._hotspot_btn.pack(side='left', padx=(0, 4))
            self._hotspot_status = tk.Label(ctrl, text='', fg='#757575', font=('', 8))
            self._hotspot_status.pack(side='left', padx=(0, 6))
        else:
            self._hotspot_btn = None
            self._hotspot_status = None

        self._scan_btn = tk.Button(
            ctrl, text="🔍 Buscar",
            font=('', 9), bg='#455A64', fg='white',
            command=self._on_scan_clicked,
        )
        self._scan_btn.pack(side='left', padx=(0, 4))

        self._flash_all_btn = tk.Button(
            ctrl, text="⚡ Flash All",
            font=('', 9, 'bold'), bg='#1565C0', fg='white',
            command=self._on_flash_all_clicked,
            state='disabled',
        )
        self._flash_all_btn.pack(side='left')

        self._scan_status = tk.Label(ctrl, text="Auto-scan activo",
                                     anchor='w', fg='#757575', font=('', 8))
        self._scan_status.pack(side='left', padx=8)

        ttk.Separator(parent, orient='horizontal').pack(fill='x', padx=8, pady=(4, 2))

        # ── 8 device slots ────────────────────────────────────────────── #
        for _ in range(WIFI_SLOTS):
            self._slots.append(
                _WifiDeviceSlot(parent, 'Flash.Horizontal.TProgressbar',
                                self._on_flash_single)
            )

        # Kick off the first automatic scan after UI is ready
        self._root.after(500, self._do_scan)

    # ── Hotspot ──────────────────────────────────────────────────────── #

    def _on_hotspot_clicked(self) -> None:
        self._hotspot_btn.configure(state='disabled')
        self._hotspot_status.configure(text="Iniciando…", fg='#E65100')
        threading.Thread(target=self._hotspot_thread, daemon=True).start()

    def _hotspot_thread(self) -> None:
        from hotspot import start_hotspot, HOTSPOT_SSID, HOTSPOT_PASSWORD
        try:
            start_hotspot(HOTSPOT_SSID, HOTSPOT_PASSWORD)
            self._root.after(0, self._on_hotspot_ok)
        except Exception as exc:
            self._root.after(0, self._on_hotspot_err, str(exc))

    def _on_hotspot_ok(self) -> None:
        from hotspot import HOTSPOT_SSID
        self._hotspot_status.configure(text=f"✅ {HOTSPOT_SSID} activo", fg='#2E7D32')
        self._hotspot_btn.configure(state='normal')
        self._log_cb(f"Hotspot '{HOTSPOT_SSID}' iniciado.", 'success')

    def _on_hotspot_err(self, msg: str) -> None:
        self._hotspot_status.configure(text="❌ Error", fg='#C62828')
        self._hotspot_btn.configure(state='normal')
        self._log_cb(f"Error al crear hotspot:\n{msg}", 'error')

    # ── Scanning ─────────────────────────────────────────────────────── #

    def _on_scan_clicked(self) -> None:
        if self._scanning:
            return
        if self._auto_scan_id is not None:
            self._root.after_cancel(self._auto_scan_id)
            self._auto_scan_id = None
        self._do_scan()

    def _do_scan(self) -> None:
        self._scanning = True
        self._scan_btn.configure(state='disabled')
        self._scan_status.configure(text="Escaneando…", fg='#E65100')
        threading.Thread(target=self._scan_thread, daemon=True).start()

    def _scan_thread(self) -> None:
        from wifi_flasher import discover_boards
        try:
            boards = discover_boards(timeout_s=5.0)
        except Exception as exc:
            boards = []
            self._root.after(0, self._log_cb, f"Error escaneo WiFi: {exc}", 'error')
        self._root.after(0, self._on_scan_done, boards)

    def _on_scan_done(self, boards: list) -> None:
        self._scanning = False
        self._scan_btn.configure(state='normal')

        boards_by_ip = {wb.ip: wb for wb in boards}

        # Remove stale devices from non-busy slots
        for slot in self._slots:
            if not slot.is_busy and slot.wb is not None:
                if slot.wb.ip not in boards_by_ip:
                    slot.clear()

        # Assign newly found devices to free slots
        occupied_ips = {s.wb.ip for s in self._slots if s.wb is not None}
        free_slots = [s for s in self._slots if s.wb is None]
        for wb in boards:
            if wb.ip not in occupied_ips and free_slots:
                free_slots.pop(0).assign(wb)
                occupied_ips.add(wb.ip)

        n_found = sum(1 for s in self._slots if s.wb is not None)
        if n_found:
            self._scan_status.configure(
                text=f"{n_found} dispositivo(s) • auto-scan", fg='#2E7D32',
            )
            if not self._flashing:
                self._flash_all_btn.configure(state='normal')
        else:
            self._scan_status.configure(text="Sin dispositivos • auto-scan", fg='#C62828')
            self._flash_all_btn.configure(state='disabled')

        if not self._flashing:
            self._auto_scan_id = self._root.after(
                WIFI_SCAN_INTERVAL_S * 1000, self._do_scan,
            )

    # ── Flashing ─────────────────────────────────────────────────────── #

    def _on_flash_single(self, wb) -> None:
        self._start_flash_queue([wb])

    def _on_flash_all_clicked(self) -> None:
        from detector import Board as _Board
        wbs = [s.wb for s in self._slots if s.wb is not None and not s.is_busy]
        wbs_sorted = sorted(wbs, key=lambda wb: 0 if wb.board == _Board.DISPLAY_HMI else 1)
        if wbs_sorted:
            self._start_flash_queue(wbs_sorted)

    @property
    def is_flashing(self) -> bool:
        return self._flashing

    def _start_flash_queue(self, boards: list) -> None:
        if self._is_blocked_cb():
            self._log_cb("Flasheo por WiFi no iniciado — descarga de firmware en curso.",
                         'info')
            return
        self._flashing = True
        self._flash_all_btn.configure(state='disabled')
        self._flash_queue = list(boards)
        self._flash_next()

    def _flash_next(self) -> None:
        if not self._flash_queue:
            self._flashing = False
            n_found = sum(1 for s in self._slots if s.wb is not None)
            if n_found:
                self._flash_all_btn.configure(state='normal')
            # Resume auto-scan
            self._auto_scan_id = self._root.after(
                WIFI_SCAN_INTERVAL_S * 1000, self._do_scan,
            )
            return
        wb = self._flash_queue.pop(0)
        slot = next((s for s in self._slots if s.wb and s.wb.ip == wb.ip), None)
        if slot is None:
            self._flash_next()
            return
        slot.set_flashing()
        slot_idx = self._slots.index(slot)
        threading.Thread(
            target=self._flash_thread, args=(wb, slot_idx), daemon=True,
        ).start()

    def _flash_thread(self, wb, slot_idx: int) -> None:
        from wifi_flasher import flash_board_wifi

        def progress_cb(msg: str, pct: Optional[int]) -> None:
            if msg.strip():
                self._root.after(0, self._log_cb, msg, '')
            if pct is not None:
                self._root.after(0, self._slots[slot_idx].update_progress, pct)

        try:
            flash_board_wifi(wb.ip, wb.board, self._firmware_base, progress_cb,
                             hw=wb.hw)
            self._root.after(0, self._on_flash_ok, wb, slot_idx)
        except Exception as exc:
            self._root.after(0, self._on_flash_err, str(exc), wb, slot_idx)

    def _on_flash_ok(self, wb, slot_idx: int) -> None:
        self._log_cb(f"¡{wb.board.value} en {wb.ip} flasheado con éxito!", 'success')
        self._slots[slot_idx].set_done()
        self._flash_next()

    def _on_flash_err(self, msg: str, wb, slot_idx: int) -> None:
        self._log_cb(f"Flash WiFi de {wb.board.value} ({wb.ip}) fallido.\n{msg}", 'error')
        self._slots[slot_idx].set_error()
        self._flash_next()


class FlasherApp:
    def __init__(self, root: tk.Tk) -> None:
        self.root = root
        self.root.title("IncuNest Firmware Flasher")
        apply_window_icon(self.root)
        # Two columns: left = logo / status / local binaries / shared log,
        # right = USB-WiFi notebook. Clamp to the screen and let the user
        # resize; the shared log absorbs any extra height.
        height = min(WINDOW_H, self.root.winfo_screenheight() - 80)
        self.root.geometry(f"{WINDOW_W}x{height}")
        self.root.minsize(WINDOW_W, 540)
        self.root.resizable(True, True)

        self._slots: list[_Slot] = []
        self._port_to_slot: dict[str, int] = {}
        self._cooldown_until: dict[str, float] = {}
        # Revision de cada motherBoard conectada (detector.detect_motherboard_hw),
        # por puerto. Se lee del eFuse en el hilo de sondeo, antes de asignar el
        # slot; sin ella la placa no se flashea (ver flasher.board_folder).
        self._mb_hw: dict[str, int] = {}
        self._sb_hint_mute_until: float = 0.0
        self._known_ports: set = set()

        cfg = load_config()
        self._force_serial_number_entry: bool = bool(cfg.get('force_serial_number', False))
        # Download the latest GitHub release on startup unless the config turns
        # it off. Default on since 2026-12 (it used to be opt-in through
        # force_download_latest_firmware, which is still honoured).
        self._auto_download: bool = bool(cfg.get(
            'download_latest_firmware',
            cfg.get('force_download_latest_firmware', True),
        )) and not firmware_is_bundled()
        # Tanda solo de motherBoards: no se distingue de la SensorBoard por el
        # tamano de flash (ver detector.identify_native_usb).
        self._solo_motherboard: bool = bool(cfg.get('solo_motherboard', False))
        self._start_on_wifi: bool = cfg.get('start_tab') == 'wifi'
        self._downloading: bool = False

        self._build_ui()
        self._init_hotplug()
        # Always ask GitHub which release is the latest, so the version line is
        # filled in; whether it is then downloaded depends on _auto_download.
        self.root.after(500, self._start_update_check)

    # ------------------------------------------------------------------ #
    # UI construction
    # ------------------------------------------------------------------ #

    def _build_ui(self) -> None:
        style = ttk.Style()
        style.configure('Flash.Horizontal.TProgressbar', thickness=18)

        # The two columns live in a PanedWindow: dragging the sash between them
        # trades width between the shared log and the USB/WiFi slots.
        body = tk.PanedWindow(self.root, orient='horizontal',
                              sashwidth=6, sashrelief='raised', showhandle=False)
        body.pack(fill='both', expand=True)

        # ================= Left column ================= #
        left = tk.Frame(body, width=LEFT_COLUMN_W)
        left.pack_propagate(False)  # width comes from the sash, not the content
        body.add(left, width=LEFT_COLUMN_W, minsize=LEFT_COLUMN_MIN_W,
                 padx=12, pady=10, stretch='never')
        # Wrapped labels follow the column width when the sash moves.
        left.bind('<Configure>', self._on_left_resized)

        # --- Logo ---
        logo_path = get_logo_path()
        if logo_path.exists():
            img = Image.open(logo_path)
            target_h = 180
            target_w = int(img.width * target_h / img.height)
            img = img.resize((target_w, target_h), Image.LANCZOS)
            self._logo_img = ImageTk.PhotoImage(img)
            tk.Label(left, image=self._logo_img).pack(pady=(0, 6))
        else:
            tk.Label(left, text="IncuNest", font=('', 16, 'bold'),
                     fg='#1565C0').pack(pady=(0, 6))

        ttk.Separator(left, orient='horizontal').pack(fill='x')

        # --- Status banner + standing hint ---
        wrap = LEFT_COLUMN_W - 8   # initial value; _on_left_resized keeps it current
        self._status_label = tk.Label(
            left, text="⏳  Conecta un dispositivo para comenzar…",
            anchor='w', justify='left', wraplength=wrap,
            font=('', 10), fg='#757575',
        )
        self._status_label.pack(fill='x', pady=(8, 2))

        # --- Aviso permanente de binarios anclados ---
        #
        # No es decorativo: un build de fabrica y uno de distribucion se
        # flashean igual y dejan la misma pantalla en la placa. Sin este aviso,
        # la unica forma de saber cual esta cargado es el sha256 del .bin.
        pinned_here = pinned_folders(get_firmware_base())
        if pinned_here:
            detail = ", ".join(
                f"{folder} ({env})" if env else folder
                for folder, env in sorted(pinned_here.items())
            )
            factory = any(
                env.endswith(FACTORY_ENV_SUFFIX) for env in pinned_here.values() if env
            )
            tk.Label(
                left,
                text="⚠  BINARIOS ANCLADOS: " + detail
                     + ("\nBuild de FÁBRICA: no empaquetar data/firmware/."
                        if factory else
                        "\nNo se actualizan desde la release."),
                anchor='w', justify='left', wraplength=wrap,
                font=('', 9, 'bold'), fg='#C62828',
            ).pack(fill='x', pady=(0, 4))

        tk.Label(
            left,
            text="Para motherBoard y SensorBoard, conecta la placa mientras "
                 "mantienes pulsado el botón de programación (BOOT / IO0).",
            anchor='w', justify='left', wraplength=wrap,
            font=('', 9), fg='#9E9E9E',
        ).pack(fill='x', pady=(0, 8))

        ttk.Separator(left, orient='horizontal').pack(fill='x')

        # --- Shared timeline log: one summary line per slot event plus
        #     everything that has no slot (hints, ignored devices, firmware
        #     updates, WiFi tab). Per-device detail lives in each slot's
        #     own console on the right. Takes all the spare height of the
        #     column, so it grows with the window. ---
        tk.Label(left, text="Registro general", anchor='w',
                 font=('', 9, 'bold'), fg='#616161').pack(fill='x', pady=(8, 2))
        self._log = scrolledtext.ScrolledText(
            left, height=LOG_LINES, state='disabled', font=('Courier', 8), wrap='word',
        )
        self._log.pack(fill='both', expand=True)

        # --- GitHub release: local vs latest version, and manual download. ---
        # Whoever flashes a batch must be able to see which firmware goes in:
        # a failed startup download only leaves a line in the log above.
        rel_frame = tk.Frame(left)
        rel_frame.pack(fill='x', pady=(10, 0))
        self._ver_label = tk.Label(
            rel_frame, text='', anchor='w', justify='left', wraplength=wrap,
            font=('', 9), fg='#424242',
        )
        self._ver_label.pack(fill='x')
        self._dl_btn = tk.Button(
            rel_frame, text="↓  Descargar última release",
            font=('', 10, 'bold'), bg='#1565C0', fg='white',
            padx=12, pady=6,
            command=self._on_download_clicked,
            state='disabled' if firmware_is_bundled() else 'normal',
        )
        self._dl_btn.pack(anchor='center', pady=(4, 6))
        self._latest_tag: Optional[str] = None
        self._latest_known = False   # True once GitHub has answered
        self._checked_once = False   # True once the startup check finished
        self._refresh_version_label()

        # --- "Actualizar binarios locales" — centred right under the log. ---
        self._upd_btn: Optional[tk.Button] = None
        self._upd_status: Optional[tk.Label] = None
        if self._get_build_sources():
            upd_frame = tk.Frame(left)
            upd_frame.pack(fill='x', pady=(12, 0))
            self._upd_btn = tk.Button(
                upd_frame, text="📂  Actualizar binarios locales",
                font=('', 10, 'bold'), bg='#37474F', fg='white',
                padx=12, pady=6,
                command=self._on_update_locals_clicked,
            )
            self._upd_btn.pack(anchor='center')
            self._upd_status = tk.Label(
                upd_frame, text='', anchor='center', justify='center', wraplength=wrap,
                fg='#757575', font=('', 9),
            )
            self._upd_status.pack(fill='x', pady=(4, 0))
        self._log.tag_config('success', foreground='#2E7D32')
        self._log.tag_config('error',   foreground='#C62828')
        self._log.tag_config('info',    foreground='#1565C0')


        # ================= Right column ================= #
        right = tk.Frame(body)
        body.add(right, minsize=RIGHT_COLUMN_MIN_W, padx=12, pady=10, stretch='always')

        notebook = ttk.Notebook(right)
        notebook.pack(fill='both', expand=True)

        # USB tab
        usb_frame = tk.Frame(notebook)
        notebook.add(usb_frame, text='  USB  ')
        for i in range(NUM_SLOTS):
            self._slots.append(_Slot(usb_frame, i, 'Flash.Horizontal.TProgressbar'))

        # WiFi tab
        wifi_frame = tk.Frame(notebook)
        notebook.add(wifi_frame, text='  WiFi  ')
        self._wifi_tab = _WifiTab(wifi_frame, self.root, self._log_line, get_firmware_base(),
                                  is_blocked_cb=lambda: self._downloading)
        if self._start_on_wifi:
            notebook.select(wifi_frame)

    def _on_left_resized(self, event: tk.Event) -> None:
        """Re-wrap every wrapping label of the left column to its new width."""
        if event.width > 1:
            wrap = max(event.width - 8, 100)
            pending = list(event.widget.winfo_children())
            while pending:
                w = pending.pop()
                pending.extend(w.winfo_children())
                if isinstance(w, tk.Label) and int(w.cget('wraplength') or 0) > 0:
                    w.configure(wraplength=wrap)

    # ------------------------------------------------------------------ #
    # Hotplug monitor
    # ------------------------------------------------------------------ #

    @staticmethod
    def _is_flasher_port(vid: Optional[int], pid: Optional[int]) -> bool:
        """True for any port this tool might care about, resolved or not.

        Includes the ambiguous native-USB PID (motherBoard in any state, or a
        virgin motherBoard/SensorBoard) — that still needs a flash-size probe
        to know which board it actually is, done in _hotplug_loop — and the
        running-SensorBoard CDC PID, which is only tracked to advise the user.
        """
        return (
            board_from_vid_pid(vid, pid) is not None
            or is_ambiguous_native_usb(vid, pid)
            or is_sensorboard_app_port(vid, pid)
        )

    def _init_hotplug(self) -> None:
        self._known_ports = {
            p.device for p in serial.tools.list_ports.comports()
            if self._is_flasher_port(p.vid, p.pid)
        }
        threading.Thread(target=self._hotplug_loop, daemon=True).start()

    def _hotplug_loop(self) -> None:
        while True:
            time.sleep(HOTPLUG_POLL_S)
            try:
                current: dict[str, object] = {
                    p.device: p for p in serial.tools.list_ports.comports()
                    if self._is_flasher_port(p.vid, p.pid)
                }
            except Exception:
                continue
            new_devices = {d: p for d, p in current.items() if d not in self._known_ports}
            self._known_ports = set(current.keys())
            for device, port_info in sorted(new_devices.items()):
                if is_sensorboard_app_port(port_info.vid, port_info.pid):
                    # SensorBoard firmware running (TinyUSB CDC): esptool can't
                    # reset it into download mode, so don't even try — tell the
                    # user how to get there. Muted right after a successful
                    # SensorBoard flash, when the freshly written app boots
                    # and enumerates on exactly this PID.
                    if time.time() >= self._sb_hint_mute_until:
                        self.root.after(
                            0, self._log_line,
                            f"SensorBoard con firmware en ejecución en {device} — no se "
                            "puede flashear así. Para reflashearla: desconecta, mantén "
                            "pulsado BOOT (IO0) mientras la conectas y no lo sueltes "
                            "hasta que el slot empiece a escribir.", 'info',
                        )
                    continue
                board = board_from_vid_pid(port_info.vid, port_info.pid)
                if board is None and is_ambiguous_native_usb(port_info.vid, port_info.pid):
                    # Blocking flash-size probe (several seconds) — safe here,
                    # this loop already runs off the Tk main thread. Reserve a
                    # slot first so the user sees what is going on meanwhile.
                    self.root.after(0, self._on_identify_start, device)
                    try:
                        # V18 o V19, por el eFuse de PSRAM del modulo: el
                        # firmware de una revision no vale para la otra.
                        board, hw = identify_native_usb(device, self._solo_motherboard)
                        if hw is not None:
                            self._mb_hw[device] = hw
                    except BoardDetectionError as exc:
                        self.root.after(0, self._on_identify_failed, device, str(exc))
                        continue
                if board is None:
                    continue
                self.root.after(0, self._on_hotplug_detected, device, board)

    def _reserve_slot(self, port: str, label: str) -> Optional[int]:
        """Claim a free slot for `port`, or return None (with a log line) if it must be ignored."""
        if time.time() < self._cooldown_until.get(port, 0.0):
            self._log_line(f"{label} en {port} ignorado (enfriamiento post-flash).", 'info')
            return None
        if port in self._port_to_slot:
            return None  # already being processed
        if self._downloading:
            self._log_line(
                f"{label} en {port} ignorado — descarga de firmware en curso.", 'info'
            )
            return None
        slot_idx = next((i for i, s in enumerate(self._slots) if s.is_free), None)
        if slot_idx is None:
            self._log_line(f"{label} en {port} ignorado — todos los slots ocupados.", 'info')
            return None
        self._port_to_slot[port] = slot_idx
        return slot_idx

    def _on_identify_start(self, port: str) -> None:
        """Ambiguous native-USB port seen: occupy a slot while the flash-size probe runs."""
        slot_idx = self._reserve_slot(port, "Dispositivo")
        if slot_idx is None:
            return
        self._slots[slot_idx].assign_pending(port)
        self._slots[slot_idx].log(
            f"Dispositivo en {port}. Identificando placa (motherBoard o SensorBoard) "
            "por tamaño de flash…", 'info',
        )
        self._log_line(f"Dispositivo en {port} → slot {slot_idx + 1} (identificando)", 'info')
        self._update_status_banner()
        self._tick_slot(slot_idx)

    def _on_identify_failed(self, port: str, msg: str) -> None:
        slot_idx = self._port_to_slot.get(port)
        if slot_idx is not None and self._slots[slot_idx].is_identifying:
            self._slots[slot_idx].log(f"No se pudo identificar la placa: {msg}", 'error')
            self._log_line(
                f"Slot {slot_idx + 1}: no se pudo identificar el dispositivo en {port}.", 'error'
            )
            self._slots[slot_idx].set_error()
            self._update_status_banner()
            self.root.after(SLOT_CLEAR_DELAY_S * 1000, self._clear_slot, slot_idx, port)
        else:
            self._log_line(f"No se pudo identificar el dispositivo en {port}: {msg}", 'error')

    def _on_hotplug_detected(self, port: str, board: Board) -> None:
        slot_idx = self._port_to_slot.get(port)
        if slot_idx is not None and self._slots[slot_idx].is_identifying:
            # Promote the slot reserved by _on_identify_start (keeps its clock
            # and its already-running tick loop).
            self._slots[slot_idx].assign(port, board)
        else:
            slot_idx = self._reserve_slot(port, board.value)
            if slot_idx is None:
                return
            self._slots[slot_idx].assign(port, board)
            self._tick_slot(slot_idx)
        label = board.value
        if board == Board.MOTHERBOARD and port in self._mb_hw:
            label += f" V{self._mb_hw[port]}"
        self._slots[slot_idx].log(f"{label} detectado en {port}.", 'info')
        self._log_line(f"{label} detectado en {port} → slot {slot_idx + 1}", 'info')
        self._update_status_banner()

        if board == Board.MOTHERBOARD and self._force_serial_number_entry:
            # Se pregunta el serial siempre, pero antes se lee el que la placa
            # ya tiene: si no cambia, no hay que reescribir la NVS y el equipo
            # conserva su identidad (token de ThingsBoard, WiFi). Ver
            # flasher.read_device_serial.
            self._slots[slot_idx].set_status('🔍  Leyendo serial…')
            threading.Thread(
                target=self._read_serial_then_ask,
                args=(port, board, slot_idx),
                daemon=True,
            ).start()
        elif board == Board.MOTHERBOARD:
            # Auto-detect: check firmware presence, preserve NVS if already flashed
            threading.Thread(
                target=self._check_firmware_present,
                args=(port, board, slot_idx),
                daemon=True,
            ).start()
        else:
            self._run_flash(port, board, slot_idx, None)

    def _read_serial_then_ask(self, port: str, board: Board, slot_idx: int) -> None:
        current = read_device_serial(port, get_firmware_base(),
                                     self._mb_hw.get(port, 18))
        self.root.after(0, self._ask_serial, port, board, slot_idx, current)

    def _ask_serial(self, port: str, board: Board, slot_idx: int,
                    current: Optional[int]) -> None:
        self._slots[slot_idx].set_status('📋  Introduce el serial…')
        dlg = _SerialNumberDialog(self.root, port, current)
        self._slots[slot_idx].set_status('')
        if dlg.result is None:
            self._cancel_slot(port, board, slot_idx)
            return

        if serial_to_write(current, dlg.result) is None:
            # El caso normal al reflashear una unidad ya fabricada. Sin escribir
            # la NVS, la placa sigue siendo el mismo dispositivo en ThingsBoard.
            self._slots[slot_idx].log(
                f"Serial {current} sin cambios — no se toca la NVS "
                "(token de ThingsBoard y WiFi conservados).", 'success')
            self._run_flash(port, board, slot_idx, None)
            return

        if current is not None:
            self._slots[slot_idx].log(
                f"Serial {current} → {dlg.result}: se reescribe la NVS. El equipo "
                "pierde el token de ThingsBoard y el WiFi guardado, y tendra que "
                "provisionarse de nuevo.", 'error')
        self._run_flash(port, board, slot_idx, dlg.result)

    def _cancel_slot(self, port: str, board: Board, slot_idx: int) -> None:
        self._slots[slot_idx].log("Flasheo cancelado por el usuario.", 'info')
        self._slots[slot_idx].reset()
        self._port_to_slot.pop(port, None)
        self._log_line(
            f"Slot {slot_idx + 1}: flasheo de {board.value} cancelado.", 'info'
        )
        self._update_status_banner()

    def _check_firmware_present(self, port: str, board: Board, slot_idx: int) -> None:
        self._slots[slot_idx].set_status('🔍  Leyendo dispositivo…')
        firmware_present = has_firmware_flashed(port)
        self.root.after(0, self._on_firmware_check_done, port, board, slot_idx, firmware_present)

    def _on_firmware_check_done(self, port: str, board: Board, slot_idx: int,
                                firmware_present: bool) -> None:
        self._slots[slot_idx].set_status('')
        if firmware_present:
            self._slots[slot_idx].log("Firmware existente — serial conservado.", 'info')
            self._run_flash(port, board, slot_idx, None)
        else:
            # Virgin board — ask for serial number before flashing
            self._slots[slot_idx].set_status('📋  Introduce el serial…')
            dlg = _SerialNumberDialog(self.root, port)
            self._slots[slot_idx].set_status('')
            if dlg.result is None:
                self._slots[slot_idx].log("Flasheo cancelado por el usuario.", 'info')
                self._slots[slot_idx].reset()
                del self._port_to_slot[port]
                self._log_line(
                    f"Slot {slot_idx + 1}: flasheo de {board.value} cancelado.", 'info'
                )
                self._update_status_banner()
                return
            self._run_flash(port, board, slot_idx, dlg.result)

    def _tick_slot(self, slot_idx: int) -> None:
        if self._slots[slot_idx].tick():
            self.root.after(500, self._tick_slot, slot_idx)

    # ------------------------------------------------------------------ #
    # Flashing flow
    # ------------------------------------------------------------------ #

    def _run_flash(self, port: str, board: Board, slot_idx: int,
                   serial_number: Optional[int] = None) -> None:
        progress_cb = self._make_progress_cb(slot_idx)
        threading.Thread(
            target=self._flash_thread,
            args=(port, board, slot_idx, progress_cb, serial_number),
            daemon=True,
        ).start()

    def _make_progress_cb(self, slot_idx: int):
        def cb(msg: str, pct: Optional[int]) -> None:
            self.root.after(0, self._update_slot_progress, slot_idx, msg, pct)
        return cb

    def _flash_thread(self, port: str, board: Board, slot_idx: int,
                      progress_cb, serial_number: Optional[int] = None) -> None:
        try:
            hw = self._mb_hw.get(port) if board == Board.MOTHERBOARD else None
            flash_board(port, board, get_firmware_base(), progress_cb, serial_number,
                        hw=hw)
            self.root.after(0, self._on_flash_ok, port, board, slot_idx)
        except Exception as exc:
            self.root.after(0, self._on_flash_err, str(exc), port, board, slot_idx)

    def _update_slot_progress(self, slot_idx: int, msg: str, pct: Optional[int]) -> None:
        if msg.strip():
            self._slots[slot_idx].log(msg)  # raw esptool output stays in its slot
        self._slots[slot_idx].update_progress(pct)

    def _on_flash_ok(self, port: str, board: Board, slot_idx: int) -> None:
        self._slots[slot_idx].log(f"¡{board.value} flasheado con éxito!", 'success')
        self._log_line(
            f"Slot {slot_idx + 1}: ¡{board.value} en {port} flasheado con éxito!", 'success'
        )
        self._slots[slot_idx].set_done()
        self._cooldown_until[port] = time.time() + POST_FLASH_COOLDOWN_S
        if board == Board.SENSORBOARD:
            self._sb_hint_mute_until = time.time() + POST_FLASH_COOLDOWN_S
        self._update_status_banner()
        self.root.after(SLOT_CLEAR_DELAY_S * 1000, self._clear_slot, slot_idx, port)

    def _on_flash_err(self, msg: str, port: str, board: Board, slot_idx: int) -> None:
        self._slots[slot_idx].log(f"Flasheo fallido.\n{msg}", 'error')
        self._log_line(
            f"Slot {slot_idx + 1}: flasheo de {board.value} en {port} fallido — "
            "detalle en la consola del slot.", 'error'
        )
        self._slots[slot_idx].set_error()
        self._update_status_banner()
        self.root.after(SLOT_CLEAR_DELAY_S * 1000, self._clear_slot, slot_idx, port)

    def _clear_slot(self, slot_idx: int, port: str) -> None:
        self._slots[slot_idx].reset()
        self._port_to_slot.pop(port, None)
        self._update_status_banner()

    # ------------------------------------------------------------------ #
    # Firmware update check
    # ------------------------------------------------------------------ #

    def _start_update_check(self) -> None:
        self._log_line("Buscando la última release en GitHub…", 'info')
        threading.Thread(target=self._update_check_thread, daemon=True).start()

    def _update_check_thread(self) -> None:
        latest, has_binaries = fetch_latest_release()
        self.root.after(0, self._on_update_check_done, latest, has_binaries)

    def _on_update_check_done(self, latest: Optional[str], has_binaries: bool) -> None:
        self._latest_tag = latest
        self._latest_known = latest is not None
        self._checked_once = True
        self._refresh_version_label()
        if latest is None:
            self._log_line("Sin conexión con GitHub — usando firmware local.", 'info')
            return
        if not has_binaries:
            self._log_line(
                f"La última release de GitHub ({latest}) no trae binarios — "
                "usando firmware local.", 'error')
            return
        if latest == get_local_release(get_firmware_base()):
            self._log_line(f"Firmware al día ({latest}).", 'info')
            return
        if firmware_is_bundled():
            self._log_line("Este flasher lleva su propio firmware dentro: no se "
                           "descarga la release.", 'info')
            return
        if not self._auto_download:
            self._log_line(
                f"Nueva versión disponible: {latest}. Pulsa «Descargar última "
                "release» para usarla.", 'info')
            return
        self._log_line(f"Nueva versión disponible: {latest}. Descargando…", 'info')
        self._start_download(latest)

    def _on_download_clicked(self) -> None:
        busy = (any(not s.is_free for s in self._slots)
                or self._wifi_tab.is_flashing)
        if self._downloading:
            return
        if busy:
            # Rewriting data/firmware/ while esptool or the OTA upload is
            # reading it would flash a mix of versions.
            self._log_line("Espera a que termine el flasheo en curso para descargar.",
                           'error')
            return
        self._log_line("Descargando la última release de GitHub…", 'info')
        self._start_download(None)

    def _start_download(self, latest: Optional[str]) -> None:
        what = f"firmware {latest}" if latest else "la última release"
        self._status_label.configure(text=f"↓  Descargando {what}…", fg='#1565C0')
        self._downloading = True
        self._dl_btn.configure(state='disabled')
        threading.Thread(target=self._download_thread, args=(latest,), daemon=True).start()

    def _download_thread(self, latest: Optional[str]) -> None:
        def progress_cb(asset_name: str, downloaded: int, total: int) -> None:
            self.root.after(0, self._on_download_progress, asset_name, downloaded, total)

        def log_cb(msg: str, level: str) -> None:
            self.root.after(0, self._log_line, msg, level)

        success = download_latest(get_firmware_base(), progress_cb, log_cb)
        self.root.after(0, self._on_download_done, success, latest)

    def _on_download_progress(self, asset_name: str, downloaded: int, total: int) -> None:
        if total > 0:
            pct = int(downloaded / total * 100)
            short = asset_name.replace('_', ' ').replace('.bin', '')
            self._status_label.configure(text=f"↓  {short}… {pct}%", fg='#1565C0')

    def _on_download_done(self, success: bool, latest: Optional[str]) -> None:
        self._downloading = False
        self._dl_btn.configure(state='normal')
        if success:
            got = get_local_release(get_firmware_base()) or latest or ''
            self._log_line(f"Firmware {got} descargado correctamente.", 'success')
            if got:
                self._latest_tag, self._latest_known = got, True
        else:
            self._log_line("Error al descargar — usando binarios locales.", 'error')
        self._refresh_version_label()
        # Los ota_data_initial.bin no viajan en la release: se generan aqui, con
        # descarga o sin ella, porque flash_board los exige.
        firmware_base = get_firmware_base()
        write_initial_ota_data(firmware_base)
        self._report_missing_binaries(firmware_base)
        self._update_status_banner()

    # ------------------------------------------------------------------ #

    def _refresh_version_label(self) -> None:
        local = get_local_release(get_firmware_base())
        local_txt = local or "sin release (binarios locales)"
        if self._latest_known:
            remote_txt = self._latest_tag
        elif self._checked_once:
            remote_txt = "sin conexión"
        else:
            remote_txt = "consultando…"
        up_to_date = self._latest_known and local == self._latest_tag
        self._ver_label.configure(
            text=f"Firmware en este equipo: {local_txt}\nÚltima release en GitHub: {remote_txt}",
            fg='#2E7D32' if up_to_date else '#424242',
        )

    def _update_status_banner(self) -> None:
        active = sum(1 for s in self._slots if not s.is_free)
        if active == 0:
            self._status_label.configure(
                text="⏳  Conecta un dispositivo para comenzar…", fg='#757575',
            )
        else:
            n = str(active)
            self._status_label.configure(
                text=f"⚡  Flasheando {n} dispositivo{'s' if active > 1 else ''}…",
                fg='#E65100',
            )

    def _log_line(self, msg: str, tag: str = '') -> None:
        self._log.configure(state='normal')
        self._log.insert('end', '> ' + msg.strip() + '\n', tag)
        self._log.see('end')
        self._log.configure(state='disabled')

    # ------------------------------------------------------------------ #
    # Local firmware update
    # ------------------------------------------------------------------ #

    def _get_build_sources(self) -> dict[str, dict[str, Path]]:
        """Return {board_folder → {dest_filename → local build output}}.

        Covers both build layouts in this repo: PlatformIO (per-env dirs,
        already-generic filenames) for motherBoard/Display HMI, and plain
        ESP-IDF (single build/ dir, project-named app binary) for SensorBoard.

        Copia TODOS los artefactos del build, no solo firmware.bin. Hasta
        2026-09 solo copiaba la app: bootloader, tabla de particiones e imagen
        SPIFFS habia que moverlos a mano, y por eso el reparto nuevo de
        particiones del 2026-09-06 no llego solo. La combinacion peligrosa es un
        partitions.bin viejo con un firmware.bin nuevo: flasher.py escribe
        spiffs.bin en el offset del CSV nuevo mientras la placa arranca con la
        tabla vieja, y el flasheo no da ningun error.
        """
        try:
            firmware_base = get_firmware_base()
            repo_root = firmware_base.parents[2]
            sources: dict[str, dict[str, Path]] = {}

            pinned = pinned_folders(firmware_base)

            mb_pio = repo_root / 'motherBoard' / '.pio' / 'build'
            # Cada revision de motherBoard a su carpeta, y solo su entorno
            # (pick_pio_env_dir con hw): IncuNest_V18 -> motherboard/,
            # IncuNest_V19 -> motherboard_hw19/.
            for board_folder, pio_dir, hw in [
                ('display_hmi', repo_root / 'Display_HMI' / '.pio' / 'build', None),
            ] + [(folder, mb_pio, mb_hw) for mb_hw, folder in MB_FOLDER_BY_HW.items()]:
                if not pio_dir.is_dir():
                    continue
                if board_folder in pinned and not pinned[board_folder]:
                    # Anclada sin declarar entorno: no se toca.
                    continue
                env_dir = pick_pio_env_dir(pio_dir, pinned.get(board_folder), hw=hw)
                if env_dir is None:
                    continue
                sources[board_folder] = {
                    name: env_dir / name
                    for name in PIO_ARTIFACTS
                    if (env_dir / name).is_file()
                }

            sb_build = repo_root / 'SensorBoard_v2' / 'build'
            sb_files = {
                'firmware.bin': sb_build / 'SensorBoard.bin',
                'bootloader.bin': sb_build / 'bootloader' / 'bootloader.bin',
                'partitions.bin': sb_build / 'partition_table' / 'partition-table.bin',
                'ota_data_initial.bin': sb_build / 'ota_data_initial.bin',
            }
            sb_present = {name: p for name, p in sb_files.items() if p.is_file()}
            if 'firmware.bin' in sb_present:
                sources['sensorboard'] = sb_present

            return sources
        except Exception:
            return {}

    def _on_update_locals_clicked(self) -> None:
        if self._upd_btn:
            self._upd_btn.configure(state='disabled')
        sources = self._get_build_sources()
        if not sources:
            if self._upd_status:
                self._upd_status.configure(text='No se encontraron binarios', fg='#C62828')
            if self._upd_btn:
                self._upd_btn.configure(state='normal')
            return
        firmware_base = get_firmware_base()
        copied: list[str] = []
        for board_folder, files in sources.items():
            dest_dir = firmware_base / board_folder
            dest_dir.mkdir(parents=True, exist_ok=True)
            for dest_name, src in files.items():
                dst = dest_dir / dest_name
                shutil.copy2(src, dst)
                # El nombre del entorno va en el registro a proposito: es lo
                # unico que distingue en pantalla un build de fabrica de uno de
                # distribucion.
                self._log_line(
                    f"Copiado: {src.parent.name}/{src.name} → {dst.name} ({board_folder})",
                    'info',
                )
            copied.append(f"{board_folder} ({len(files)})")

        write_initial_ota_data(firmware_base)
        self._report_missing_binaries(firmware_base)

        if self._upd_status:
            self._upd_status.configure(text=f"✓ {', '.join(copied)}", fg='#2E7D32')
        if self._upd_btn:
            self._upd_btn.configure(state='normal')

    def _report_missing_binaries(self, firmware_base: Path) -> None:
        """Avisa en el registro de lo que la secuencia de flasheo espera y no hay.

        Sin esto, un hueco no sale hasta el FileNotFoundError de flash_board,
        con la placa delante y en fabrica.
        """
        gaps = missing_files(firmware_base)
        if not gaps:
            return
        for folder, names in gaps.items():
            if folder in OPTIONAL_RELEASE_FOLDERS:
                # Not fitted in any incubator yet: an empty folder is normal.
                self._log_line(f"{folder}: sin binarios (todavía no se usa).", 'info')
                continue
            self._log_line(f"Faltan en {folder}: {', '.join(names)}", 'error')


if __name__ == '__main__':
    root = tk.Tk()
    FlasherApp(root)
    root.mainloop()
