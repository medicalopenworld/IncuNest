import json
import hashlib
import urllib.request
from pathlib import Path
from typing import Callable, Optional

_REPO = "medicalopenworld/IncuNest"
_API_URL = f"https://api.github.com/repos/{_REPO}/releases/latest"
_HEADERS = {"User-Agent": "IncuNest-Flasher/1.0"}

# GitHub release asset name → local path relative to firmware_base.
#
# Tiene que cubrir todo lo que flasher.py::_BOARD_FILES espera, menos los
# ota_data_initial.bin, que se generan en local (flasher.write_initial_ota_data)
# y por eso no hacen falta como asset. Un fichero que falte aqui NO da error de
# flasheo: se queda la copia vieja en data/firmware/ y la placa sale de fabrica
# con una mezcla de versiones. Hasta 2026-09 faltaba la SensorBoard entera y la
# imagen SPIFFS del HMI.
_ASSET_MAP = {
    "motherboard_bootloader.bin":       "motherboard/bootloader.bin",
    "motherboard_partitions.bin":       "motherboard/partitions.bin",
    "motherboard_firmware.bin":         "motherboard/firmware.bin",
    # motherBoard V19 (IncuNest_V19). La V18 conserva los nombres de siempre
    # (motherboard_*) para que un flasher antiguo siga bajando la V18; uno
    # antiguo ignora estos y nunca graba la V19.
    "motherboard_hw19_bootloader.bin":  "motherboard_hw19/bootloader.bin",
    "motherboard_hw19_partitions.bin":  "motherboard_hw19/partitions.bin",
    "motherboard_hw19_firmware.bin":    "motherboard_hw19/firmware.bin",
    "display_hmi_bootloader.bin":       "display_hmi/bootloader.bin",
    "display_hmi_partitions.bin":       "display_hmi/partitions.bin",
    "display_hmi_firmware.bin":         "display_hmi/firmware.bin",
    "display_hmi_ota_data_initial.bin": "display_hmi/ota_data_initial.bin",
    # display_hmi_spiffs.bin ya no: el HMI no flashea imagen del sistema de
    # archivos, asi que descargarla solo dejaria 6 MB muertos en disco.
    # Ver _BOARD_FILES en flasher.py.
    "sensorboard_bootloader.bin":       "sensorboard/bootloader.bin",
    "sensorboard_partitions.bin":       "sensorboard/partitions.bin",
    "sensorboard_firmware.bin":         "sensorboard/firmware.bin",
    "sensorboard_ota_data_initial.bin": "sensorboard/ota_data_initial.bin",
}

# Board folders whose absence from the release is expected, so it is logged as
# info and not as an error.
#
# The SensorBoard is not fitted in any incubator yet (decision 2026-12-18) and
# release.yml does not build it: every download printed a red "La release no
# trae sensorboard_*", a false alarm that teaches people to ignore the log. It
# is still downloaded if a release ever carries it, and "Actualizar binarios
# locales" still copies it from SensorBoard_v2/build. When the SensorBoard
# arrives, add it to release.yml and remove it from here.
OPTIONAL_RELEASE_FOLDERS = ("sensorboard",)


# Marcador de "los binarios de esta carpeta estan puestos a mano, no los pises".
#
# Dos rutas rellenan data/firmware/<placa>/ sin preguntar: esta descarga de la
# ultima release y el boton "Actualizar binarios locales" de main.py. Las dos
# dejan la pantalla igual, asi que una tanda entera se puede flashear con un
# firmware que no es el que se creia. Dos casos reales:
#
#   - Firmware de fabrica: el entorno con sufijo _factory (ver
#     FACTORY_ENV_SUFFIX en main.py) lleva dentro la ONOMONDO_API_KEY y por eso
#     nunca sale en una release ni se copia solo. Hay que ponerlo a mano.
#   - Firmware recien compilado y aun no publicado: manifest.json con
#     "release": null hace que check_update_available diga siempre que hay
#     actualizacion, asi que el siguiente arranque con red se lo lleva por
#     delante y lo sustituye por el de la ultima release.
#
# El marcador es un fichero de texto; su primera linea "env=<entorno>" dice de
# que build de PlatformIO salieron los binarios, para poder refrescarlos sin
# volver al de distribucion por accidente.
PIN_MARKER = "NO_SOBRESCRIBIR.txt"
PIN_BOARD_FOLDERS = ("motherboard", "motherboard_hw19", "display_hmi", "sensorboard")


def read_pin(firmware_base: Path, board_folder: str) -> Optional[str]:
    """Entorno anclado en esa carpeta, '' si el marcador no lo dice, None si no hay marcador."""
    path = firmware_base / board_folder / PIN_MARKER
    if not path.is_file():
        return None
    try:
        for line in path.read_text(encoding="utf-8").splitlines():
            if line.strip().startswith("env="):
                return line.split("=", 1)[1].strip()
    except Exception:
        pass
    return ""


def pinned_folders(firmware_base: Path) -> dict[str, str]:
    """{carpeta → entorno anclado} de todas las placas con marcador."""
    found = {f: read_pin(firmware_base, f) for f in PIN_BOARD_FOLDERS}
    return {f: env for f, env in found.items() if env is not None}


def _sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _fetch_json(url: str) -> Optional[dict]:
    try:
        req = urllib.request.Request(url, headers=_HEADERS)
        with urllib.request.urlopen(req, timeout=10) as resp:
            return json.loads(resp.read().decode("utf-8"))
    except Exception:
        return None


def _fetch_bytes(url: str,
                 progress_cb: Optional[Callable] = None,
                 asset_name: str = "") -> Optional[bytes]:
    try:
        req = urllib.request.Request(url, headers=_HEADERS)
        with urllib.request.urlopen(req, timeout=60) as resp:
            total = int(resp.headers.get("Content-Length", 0))
            chunks: list[bytes] = []
            received = 0
            while True:
                chunk = resp.read(16384)
                if not chunk:
                    break
                chunks.append(chunk)
                received += len(chunk)
                if progress_cb:
                    progress_cb(asset_name, received, total)
            return b"".join(chunks)
    except Exception:
        return None


def get_local_release(firmware_base: Path) -> Optional[str]:
    path = firmware_base / "manifest.json"
    if not path.exists():
        return None
    try:
        return json.loads(path.read_text(encoding="utf-8")).get("release")
    except Exception:
        return None


def release_has_binaries(info: dict) -> bool:
    """True if the release carries manifest.json; without it nothing is downloaded."""
    return any(a.get("name") == "manifest.json" for a in info.get("assets", []))


def fetch_latest_release() -> tuple[Optional[str], bool]:
    """(latest GitHub release tag, whether it carries binaries); (None, False) offline."""
    info = _fetch_json(_API_URL)
    if not info:
        return None, False
    return info.get("tag_name"), release_has_binaries(info)


def check_update_available(firmware_base: Path) -> tuple[bool, Optional[str]]:
    """Returns (update_available, latest_tag). latest_tag is None on network error."""
    info = _fetch_json(_API_URL)
    if not info:
        return False, None
    latest = info.get("tag_name")
    local = get_local_release(firmware_base)
    return (local != latest), latest


def download_latest(firmware_base: Path,
                    progress_cb: Optional[Callable[[str, int, int], None]] = None,
                    log_cb: Optional[Callable[[str, str], None]] = None) -> bool:
    """Download all firmware assets from the latest GitHub release.

    progress_cb(asset_name, downloaded_bytes, total_bytes)
    log_cb(mensaje, nivel) — para que un asset ausente o con hash malo salga en
    el registro. Antes se saltaba en silencio, que es como el hueco de la
    SensorBoard aguanto sin que nadie lo viera.
    Returns True on success.
    """
    def _log(msg: str, level: str = 'info') -> None:
        if log_cb:
            log_cb(msg, level)

    info = _fetch_json(_API_URL)
    if not info:
        _log("No se ha podido consultar GitHub (sin red o sin respuesta).", 'error')
        return False
    tag = info.get("tag_name") or "?"

    assets_by_name = {a["name"]: a["browser_download_url"] for a in info.get("assets", [])}

    manifest_url = assets_by_name.get("manifest.json")
    if not manifest_url:
        # Happens when the latest release was not published by release.yml
        # (the April 2026 one has no files) or the ones that had files were
        # deleted.
        _log(f"La última release de GitHub ({tag}) no trae binarios "
             "(falta manifest.json).", 'error')
        return False
    manifest_data = _fetch_bytes(manifest_url)
    if not manifest_data:
        _log("Error al descargar manifest.json.", 'error')
        return False
    try:
        manifest = json.loads(manifest_data.decode("utf-8"))
    except Exception:
        _log("El manifest.json de la release no se puede leer.", 'error')
        return False

    checksums: dict[str, str] = manifest.get("files", {})

    skipped: list[str] = []
    pinned = pinned_folders(firmware_base)
    for folder, env in sorted(pinned.items()):
        _log(
            f"Binarios anclados en {folder}" + (f" ({env})" if env else "")
            + f" por {PIN_MARKER} — esa carpeta no se actualiza desde la release.",
            'info',
        )

    # All or nothing: download and verify EVERYTHING in memory first, and only
    # then write to disk. Each file used to be written as it arrived, so a
    # network drop or a bad checksum halfway left data/firmware/ with a new
    # partitions.bin next to an old firmware.bin (or the reverse) and an
    # unchanged manifest: a version mix that flashes without any error.
    downloaded: dict[Path, bytes] = {}
    for asset_name, local_rel in _ASSET_MAP.items():
        if Path(local_rel).parts[0] in pinned:
            continue
        url = assets_by_name.get(asset_name)
        if not url:
            skipped.append(asset_name)
            continue
        data = _fetch_bytes(url, progress_cb, asset_name)
        if data is None:
            _log(f"Error al descargar {asset_name}. No se ha cambiado ningún fichero.",
                 'error')
            return False
        expected = checksums.get(asset_name)
        if expected and _sha256(data) != expected:
            _log(f"Checksum incorrecto en {asset_name}. No se ha cambiado ningún fichero.",
                 'error')
            return False
        downloaded[firmware_base / Path(local_rel)] = data

    for dest, data in downloaded.items():
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)

    optional = [n for n in skipped
                if Path(_ASSET_MAP[n]).parts[0] in OPTIONAL_RELEASE_FOLDERS]
    required = [n for n in skipped if n not in optional]
    if required:
        _log(
            "La release no trae " + ", ".join(required)
            + " — se mantiene la copia local de esos ficheros.",
            'error',
        )
    if optional:
        folders = sorted({Path(_ASSET_MAP[n]).parts[0] for n in optional})
        _log(
            "La release no trae " + ", ".join(folders)
            + " (todavía no se publica) — se mantiene la copia local.",
            'info',
        )

    # El manifiesto guarda el sha256 de lo que hay en disco, no el de la
    # release: de una carpeta anclada no se ha descargado nada, asi que su
    # checksum se quita en vez de mentir. El campo "release" si se guarda, o
    # el flasher volveria a intentar la descarga en cada arranque.
    if pinned:
        manifest["files"] = {
            name: digest for name, digest in checksums.items()
            if name not in _ASSET_MAP
            or Path(_ASSET_MAP[name]).parts[0] not in pinned
        }
        manifest["pinned"] = {f: env for f, env in sorted(pinned.items())}

    (firmware_base / "manifest.json").write_text(
        json.dumps(manifest, indent=2, ensure_ascii=False), encoding="utf-8"
    )
    return True
