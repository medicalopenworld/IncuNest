import json
import os
import socket
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from concurrent.futures import TimeoutError as FuturesTimeout
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Optional

import requests
from requests.auth import HTTPBasicAuth
from requests_toolbelt import MultipartEncoder, MultipartEncoderMonitor

from detector import Board, MB_HW_V18
from flasher import board_folder

_BOARD_FOLDER: dict[Board, str] = {
    Board.MOTHERBOARD: 'motherboard',
    Board.DISPLAY_HMI: 'display_hmi',
}

# Mismos identificadores que FW_BOARD_ID_* en shared/include/fw_image_tag.h:
# el firmware los publica en /get_fw_version y los compara con la cabecera de
# abajo antes de escribir un solo byte en la flash.
_BOARD_ID: dict[Board, str] = dict(_BOARD_FOLDER)
_BOARD_BY_ID: dict[str, Board] = {v: k for k, v in _BOARD_ID.items()}

# Con esta cabecera la herramienta declara a que placa CREE que esta hablando.
# El dispositivo la contrasta con su propia identidad y corta la subida si no
# coincide, que es exactamente lo que faltaba el 2026-09-08.
_BOARD_HEADER = 'X-IncuNest-Board'

# LAS CREDENCIALES YA NO VAN EN EL FUENTE.
#
# Antes estaban aqui en claro, con el comentario de que era aceptable por ser
# una herramienta de taller en red local. No lo era: este repositorio es
# PUBLICO, asi que la contrasena del servidor web de todas las placas estaba
# publicada en GitHub. Se rotaron el 2026-09-15 y la nueva no vuelve al fuente.
#
# Se leen del entorno, igual que hace tools/bench_tests:
#
#   set INCUNEST_WEB_USER=...
#   set INCUNEST_WEB_PASS=...
#
# O de un web_credentials.json, junto al .exe o empaquetado dentro (solo en el
# .exe INTERNO, ver build_interno.py). Nunca se versiona ni se publica.
#
# Por entorno y no por argumento de linea de comandos a proposito: un argumento
# se ve en el listado de procesos de la maquina.
#
# INCUNEST_WEB_USER_LEGACY / _PASS_LEGACY son opcionales y existen solo para
# alcanzar unidades que todavia no han recibido firmware nuevo: hasta que se
# actualicen siguen aceptando la credencial vieja. En cuanto no queden equipos
# antiguos, se borran.
_WEB_USER = os.environ.get('INCUNEST_WEB_USER')
_WEB_PASS = os.environ.get('INCUNEST_WEB_PASS')
_WEB_USER_LEGACY = os.environ.get('INCUNEST_WEB_USER_LEGACY')
_WEB_PASS_LEGACY = os.environ.get('INCUNEST_WEB_PASS_LEGACY')

# Credencial que lleva un equipo compilado SIN Credentials.h real, como los
# binarios de la release de CI. No es un secreto: esta en claro en
# include/protocol/Credentials_public.h. Se prueba siempre, para poder rescatar
# por WiFi un equipo grabado asi.
_PUBLIC_DEFAULT = ('incunest', 'changeme')

CREDENTIALS_FILE = 'web_credentials.json'

# Intentos de subida cuando falla la RED (no la contrasena ni el binario), y
# cuanto se espera a que el equipo vuelva a responder entre uno y otro.
_UPLOAD_ATTEMPTS = 3
_RECOVERY_TIMEOUT_S = 45.0


def _load_file_credentials() -> list[tuple[str, str]]:
    """Pares (usuario, contrasena) de web_credentials.json, o [] si no hay.

    Formato: [{"user": "...", "password": "..."}, ...], en orden de prueba.
    Un fichero junto al ejecutable gana al que va empaquetado dentro.
    """
    if getattr(sys, 'frozen', False):
        folders = [Path(sys.executable).parent, Path(getattr(sys, '_MEIPASS', ''))]
    else:
        folders = [Path(__file__).parent.parent]
    for folder in folders:
        path = folder / CREDENTIALS_FILE
        if not path.is_file():
            continue
        try:
            data = json.loads(path.read_text(encoding='utf-8'))
            return [(str(c['user']), str(c['password'])) for c in data]
        except (OSError, ValueError, KeyError, TypeError):
            continue  # fichero roto: se prueba el siguiente
    return []


_FILE_CREDENTIALS = _load_file_credentials()


def _auth_sequence(board: Board) -> list:
    """Credenciales a probar, en orden y sin repetir.

    Entorno, fichero y, al final, la publica por defecto.
    """
    pairs = [
        (_WEB_USER, _WEB_PASS),
        (_WEB_USER_LEGACY, _WEB_PASS_LEGACY),
        *_FILE_CREDENTIALS,
        _PUBLIC_DEFAULT,
    ]
    unique = dict.fromkeys(p for p in pairs if p[0] and p[1])
    seq: list = [HTTPBasicAuth(user, password) for user, password in unique]
    # La motherBoard admite ademas un intento sin autenticacion: hay revisiones
    # de firmware antiguas en las que /update no la pedia.
    if board is Board.MOTHERBOARD:
        seq.append(None)
    return seq


def _has_private_credentials() -> bool:
    """True si hay alguna credencial ademas de la publica por defecto."""
    return bool((_WEB_USER and _WEB_PASS)
                or (_WEB_USER_LEGACY and _WEB_PASS_LEGACY)
                or _FILE_CREDENTIALS)


def _accepted_auth_first(ip: str, sequence: list) -> list:
    """Pone delante la credencial que el equipo acepta, sin subir nada.

    /update solo contesta 401 despues de recibir el binario entero, asi que
    probar contrasenas ahi cuesta una subida completa por cada una.
    /serverIndex pide la misma credencial y es una pagina pequena. Si no
    distingue (la sirve sin pedirla, o no responde) se deja el orden que habia.
    """
    def status(auth) -> Optional[int]:
        try:
            return requests.get(f'http://{ip}/serverIndex', auth=auth,
                                timeout=4.0).status_code
        except requests.RequestException:
            return None

    if status(None) != 401:
        return sequence
    for auth in sequence:
        if auth is not None and status(auth) == 200:
            return [auth] + [a for a in sequence if a is not auth]
    return sequence


def _wait_until_back(ip: str) -> str:
    """Espera a que el equipo vuelva a responder; su version, o '?' si no vuelve."""
    deadline = time.monotonic() + _RECOVERY_TIMEOUT_S
    while True:
        version = _get_fw_version(ip)
        if version != '?' or time.monotonic() >= deadline:
            return version
        time.sleep(2.0)

_MDNS_SERVICE = '_http._tcp.local.'


@dataclass
class WifiBoard:
    ip: str
    board: Board
    fw_version: str
    hostname: str = ''
    sn: Optional[int] = None
    # Revision de la motherBoard tal como la declara ella misma ("hw" en
    # /get_fw_version, motherBoard 18.62.0 en adelante). None: no la declara.
    hw: Optional[int] = None


# The HMI firmware builds its hostname from WIFI_NAME "IncuNest-Display"
# (Display_HMI/include/main.h) — with a hyphen. Older builds and some field
# units used an underscore, so both spellings are accepted; matching only the
# underscore made every HMI fall through to the bare "IncuNest" prefix and be
# labelled (and flashed!) as a motherBoard.
_HMI_HOSTNAME_PREFIXES = ('incunest-display', 'incunest_display')


def _board_from_hostname(hostname: str) -> Optional[Board]:
    """Parse an mDNS hostname (with or without .local) into a Board type."""
    name = hostname.split('.')[0].lower()  # mDNS names are case-insensitive
    if name.startswith(_HMI_HOSTNAME_PREFIXES):
        return Board.DISPLAY_HMI
    if name.startswith('incunest'):
        return Board.MOTHERBOARD
    return None


def _sn_from_hostname(hostname: str) -> Optional[int]:
    """Extract serial number from hostname, e.g. 'IncuNest_Display-7' or 'IncuNest-42.local' → 7 / 42."""
    try:
        name = hostname.split('.')[0]  # strip .local
        return int(name.split('-')[-1])
    except (ValueError, IndexError):
        return None


def _resolve_hostname(ip: str) -> str:
    """Reverse-lookup hostname via OS mDNS resolver; returns '' on failure.

    Runs in a daemon thread so a slow resolver does not block the caller.
    """
    result: list[str] = ['']

    def _work() -> None:
        try:
            result[0] = socket.gethostbyaddr(ip)[0]
        except Exception:
            pass

    t = threading.Thread(target=_work, daemon=True)
    t.start()
    t.join(timeout=1.0)
    return result[0]


def flash_board_wifi(
    ip: str,
    board: Board,
    firmware_base: Path,
    progress_cb: Callable[[str, Optional[int]], None],
    timeout_s: float = 120.0,
    hw: Optional[int] = None,
) -> None:
    """Flash firmware.bin to an ESP32 via HTTP OTA POST /update.

    Uses MultipartEncoderMonitor for real network-level progress (0–98%).
    Prueba todas las credenciales de _auth_sequence, y si se corta la red
    repite la subida hasta _UPLOAD_ATTEMPTS veces.
    Raises RuntimeError on auth failure, FAIL response, or unexpected response.
    """
    # motherBoard: el binario de SU revision (hw declarado por la placa). Sin
    # declaracion (firmware anterior a 18.62.0) se trata como V18, como hasta
    # ahora; si en realidad es una V19, la placa rechaza la imagen por su marca
    # (fw_image_tag.h) antes de escribir nada.
    if board == Board.MOTHERBOARD:
        folder = board_folder(board, MB_HW_V18 if hw is None else hw)
    else:
        folder = _BOARD_FOLDER[board]
    fw_path = firmware_base / folder / 'firmware.bin'
    if not fw_path.exists():
        raise FileNotFoundError(f'firmware.bin no encontrado: {fw_path}')

    progress_cb('Conectando…', None)

    sequence = _accepted_auth_first(ip, _auth_sequence(board))
    version_before = _get_fw_version(ip)
    for attempt in range(1, _UPLOAD_ATTEMPTS + 1):
        try:
            _upload(ip, board, fw_path, sequence, progress_cb, timeout_s)
            return
        except (requests.ConnectionError, requests.Timeout) as exc:
            progress_cb(f'Conexión cortada con {ip} (intento {attempt} de '
                        f'{_UPLOAD_ATTEMPTS}). Esperando al equipo…', 0)
            version_now = _wait_until_back(ip)
            if '?' not in (version_before, version_now) and version_now != version_before:
                # Se corto la respuesta, no la subida: ya arranco con lo nuevo.
                progress_cb('', 99)
                return
            if attempt == _UPLOAD_ATTEMPTS:
                raise RuntimeError(
                    f'Se cortó la conexión con {ip} en {_UPLOAD_ATTEMPTS} intentos. '
                    'Acerca el equipo al router o usa el cable USB.'
                ) from exc


def _upload(ip: str, board: Board, fw_path: Path, sequence: list,
            progress_cb: Callable[[str, Optional[int]], None],
            timeout_s: float) -> None:
    """Una subida a /update, probando las credenciales de `sequence` en orden."""
    for auth in sequence:
        with open(fw_path, 'rb') as fw_file:
            encoder = MultipartEncoder(
                fields={'update': ('firmware.bin', fw_file, 'application/octet-stream')}
            )
            monitor = MultipartEncoderMonitor(
                encoder,
                lambda m: progress_cb('', int(m.bytes_read * 98 / m.len)),
            )
            resp = requests.post(
                f'http://{ip}/update',
                params={'board': _BOARD_ID[board]},
                data=monitor,
                headers={
                    'Content-Type': monitor.content_type,
                    _BOARD_HEADER: _BOARD_ID[board],
                },
                auth=auth,
                timeout=timeout_s,
            )
        if resp.status_code == 401:
            continue
        try:
            body = resp.text.strip()
        except Exception:
            body = ''  # ESP32 reset TCP mid-response after restart — treat 200 as success
        if body.startswith('FAIL'):
            # El firmware nuevo explica por que: la causa mas probable es que
            # este binario no sea de esta placa (ver fw_image_tag.h).
            reason = body[len('FAIL'):].lstrip(': ').strip()
            raise RuntimeError(
                f'El dispositivo rechazó la actualización ({ip})'
                + (f': {reason[:80]}' if reason else '')
            )
        if body not in ('OK', ''):
            raise RuntimeError(f'Respuesta inesperada ({ip}): {body[:50]}')
        progress_cb('', 99)
        return

    hint = '' if _has_private_credentials() else (
        '. Este flasher no lleva la contraseña de los equipos: usa el .exe '
        'INTERNO o abre ACTUALIZAR_POR_WIFI.cmd')
    raise RuntimeError(
        f'Autenticación fallida en {ip} — ninguna credencial funcionó{hint}')


def _get_fw_version(ip: str, timeout: float = 2.0) -> str:
    """GET /get_fw_version and return the version string, or '?' on any failure."""
    try:
        resp = requests.get(f'http://{ip}/get_fw_version', timeout=timeout)
        if resp.status_code == 200:
            return resp.json().get('version', '?')
    except Exception:
        pass
    return '?'


def _board_from_declaration(data: dict) -> Optional[Board]:
    """Board type as declared by the device itself in /get_fw_version.

    This is the only non-guess in the whole file: the firmware answers with its
    own FW_BOARD_ID_* constant. Everything else here infers the board from a
    naming convention or from which endpoints happen to answer.
    """
    if not isinstance(data, dict):
        return None
    return _BOARD_BY_ID.get(str(data.get('board', '')).strip().lower())


def _hw_from_declaration(data: dict) -> Optional[int]:
    """Revision de motherBoard declarada en /get_fw_version ("hw"), o None."""
    if not isinstance(data, dict):
        return None
    try:
        return int(data.get('hw'))
    except (TypeError, ValueError):
        return None


def _get_fw_hw(ip: str, timeout: float = 2.0) -> Optional[int]:
    """GET /get_fw_version y devuelve "hw", o None si no lo declara o falla."""
    try:
        resp = requests.get(f'http://{ip}/get_fw_version', timeout=timeout)
        if resp.status_code == 200:
            return _hw_from_declaration(resp.json())
    except Exception:
        pass
    return None


def _identify_board_type(ip: str, timeout: float = 0.5) -> Optional[Board]:
    """Return the board type of the device at ip, or None if inconclusive.

    Asks the device first ("board" in /get_fw_version, firmware from 2026-09-08
    on). Older firmware does not answer that, so it falls back to probing
    /get_freq, which only the Display HMI serves.

    Returns None when the answer is ambiguous (connection error or unexpected
    status), so _probe_ip can skip the host rather than risk flashing the wrong
    firmware onto it.
    """
    try:
        resp = requests.get(f'http://{ip}/get_fw_version', timeout=timeout)
        if resp.status_code == 200:
            declared = _board_from_declaration(resp.json())
            if declared is not None:
                return declared
    except Exception:
        pass
    try:
        resp = requests.get(f'http://{ip}/get_freq', timeout=timeout)
        if resp.status_code == 200:
            return Board.DISPLAY_HMI
        if resp.status_code == 404:
            return Board.MOTHERBOARD
    except Exception:
        pass
    return None


def _resolve_board(ip: str, hostname_board: Board) -> Board:
    """Board type for an mDNS hit: what the device says wins over the hostname.

    The hostname only tells us the device is an IncuNest one; deriving the board
    from it is a guess about a naming convention, and guessing wrong means
    pushing motherBoard firmware onto an HMI — which is what happened on
    2026-09-08, because the HMI advertises "IncuNest-Display-<sn>" and the
    parser here only knew "IncuNest_Display". The device is authoritative; the
    hostname is only the fallback when it cannot be reached.
    """
    return _identify_board_type(ip) or hostname_board


def _discover_mdns(timeout_s: float) -> list[WifiBoard]:
    """Browse mDNS _http._tcp.local for IncuNest services."""
    from zeroconf import Zeroconf, ServiceBrowser, ServiceStateChange

    found: list[tuple[str, Board, str]] = []
    lock = threading.Lock()

    def on_change(zeroconf, service_type, name, state_change):
        if state_change is not ServiceStateChange.Added:
            return
        hostname = name.split('.')[0]
        board = _board_from_hostname(hostname)
        if board is None:
            return
        info = zeroconf.get_service_info(service_type, name)
        if info and info.addresses:
            ip = socket.inet_ntoa(info.addresses[0])
            with lock:
                if not any(e[0] == ip for e in found):
                    found.append((ip, board, hostname))

    zc = Zeroconf()
    try:
        browser = ServiceBrowser(zc, _MDNS_SERVICE, handlers=[on_change])
        time.sleep(timeout_s)
        browser.cancel()
    finally:
        zc.close()

    return [
        WifiBoard(
            ip=ip, board=_resolve_board(ip, board),
            fw_version=_get_fw_version(ip),
            hostname=hostname,
            sn=_sn_from_hostname(hostname),
            hw=_get_fw_hw(ip),
        )
        for ip, board, hostname in found
    ]


# Windows Mobile Hotspot always uses this /24, and it is where the boards are.
_HOTSPOT_SUBNET = '192.168.137'

# Hosts probed at once. Three /24 subnets (hotspot, LAN, Hyper-V) must fit in
# the 2.5 s discover_boards() gives the scan; most hosts burn the full 0.3 s.
_SCAN_WORKERS = 150


def _local_subnets() -> list[str]:
    """Return /24 subnet prefixes for the local IPv4 interfaces, likeliest first.

    Link-local addresses (169.254.x.x) are skipped: they belong to adapters with
    no network, and scanning them used up the whole time budget before the
    hotspot was reached. The hotspot goes first and the Hyper-V switches last
    (not skipped: an external switch carries the real LAN).

    Uses ifaddr to enumerate all adapters so the hotspot interface (e.g.
    192.168.137.x) is included even when the PC also has internet access on a
    different adapter.  Falls back to the socket routing trick, then to the
    Windows hotspot default '192.168.137'.
    """
    try:
        import ifaddr
        seen: list[str] = []
        virtual: set[str] = set()
        for adapter in ifaddr.get_adapters():
            for ip_info in adapter.ips:
                if not isinstance(ip_info.ip, str):
                    continue  # skip IPv6 tuples
                if (ip_info.ip.startswith(('127.', '169.254.'))
                        or ip_info.ip == '0.0.0.0'):
                    continue
                base = ip_info.ip.rsplit('.', 1)[0]
                if base not in seen:
                    seen.append(base)
                    if 'hyper-v' in str(adapter.nice_name).lower():
                        virtual.add(base)
        if seen:
            return sorted(seen, key=lambda b: (b != _HOTSPOT_SUBNET, b in virtual))
    except Exception:
        pass
    # socket fallback: finds only the internet-facing interface
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s.connect(('8.8.8.8', 80))
            ip = s.getsockname()[0]
        finally:
            s.close()
        if not ip.startswith('127.'):
            return [ip.rsplit('.', 1)[0]]
    except Exception:
        pass
    return [_HOTSPOT_SUBNET]


def _probe_ip(ip: str) -> Optional[WifiBoard]:
    """Return a WifiBoard if ip hosts an IncuNest device, else None."""
    try:
        resp = requests.get(f'http://{ip}/get_fw_version', timeout=0.3)
        if resp.status_code != 200:
            return None
        data = resp.json()
        fw_version = data.get('version', '?')
        sn: Optional[int] = data.get('sn', None)
        # Lo que declara el dispositivo va primero; si es firmware antiguo que
        # no lo declara, se cae al sondeo de endpoints.
        board = _board_from_declaration(data) or _identify_board_type(ip)
        if board is None:
            return None
        if sn is None:
            # Firmware without sn field — try OS mDNS reverse lookup
            hostname = _resolve_hostname(ip)
            sn = _sn_from_hostname(hostname)
        return WifiBoard(ip=ip, board=board, fw_version=fw_version, sn=sn,
                         hw=_hw_from_declaration(data))
    except Exception:
        return None


def _discover_subnet(timeout_s: float) -> list[WifiBoard]:
    """Scan all 254 hosts across every local /24 subnet concurrently."""
    subnets = _local_subnets()
    ips = [f'{base}.{i}' for base in subnets for i in range(1, 255)]
    results: list[WifiBoard] = []

    with ThreadPoolExecutor(max_workers=_SCAN_WORKERS) as ex:
        futures = {ex.submit(_probe_ip, ip) for ip in ips}
        try:
            for future in as_completed(futures, timeout=timeout_s):
                try:
                    wb = future.result()
                    if wb is not None:
                        results.append(wb)
                except Exception:
                    pass
        except FuturesTimeout:
            for f in futures:
                f.cancel()

    return results


def discover_boards(timeout_s: float = 5.0) -> list[WifiBoard]:
    """Discover IncuNest boards via mDNS + subnet scan, merged and deduplicated.

    Both scans always run: mDNS may find devices with the new firmware while older
    devices (no MDNS.addService) are only reachable via subnet scan.
    """
    mdns_results: list[WifiBoard] = []
    try:
        mdns_results = _discover_mdns(timeout_s / 2)
    except Exception:
        pass

    subnet_results = _discover_subnet(timeout_s / 2)

    # Prefer mDNS entries (carry hostname + sn); fill in IPs only seen by subnet scan
    seen_ips = {wb.ip for wb in mdns_results}
    combined = list(mdns_results)
    for wb in subnet_results:
        if wb.ip not in seen_ips:
            combined.append(wb)
    return combined
