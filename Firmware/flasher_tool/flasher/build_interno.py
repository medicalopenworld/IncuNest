"""Construye IncuNest_Flasher_INTERNO.exe: un solo fichero que actualiza por WiFi.

Lleva DENTRO el firmware de un paquete ya preparado y las contrasenas del
servidor web de los equipos. Es de uso interno: no se versiona, no se publica y
no se cuelga en una release (este repositorio es publico).

    python build_interno.py --paquete <carpeta IncuNest_Flasher_vX> \\
                            --credenciales <motherBoard/include/Credentials.h>

Se niega a empaquetar un firmware con ONOMONDO_API_KEY dentro (paquetes de
FABRICA): esa clave abre todas las SIM de la organizacion.

NUNCA imprime el valor de una contrasena ni de una clave.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from check_no_secrets import read_fleet_secrets, scan
from flasher import missing_files
from wifi_flasher import CREDENTIALS_FILE

HERE = Path(__file__).parent


def read_web_credentials(header: Path) -> dict[str, str]:
    """Usuario y contrasena del servidor web declarados en un Credentials.h."""
    text = header.read_text(encoding='utf-8', errors='ignore')
    out = {}
    for key, macro in (('user', 'WEB_SERVER_USERNAME'), ('password', 'WEB_SERVER_PASSWORD')):
        m = re.search(r'^\s*#\s*define\s+' + macro + r'\s+"([^"]+)"', text, re.M)
        if not m:
            raise SystemExit(f'{header} no define {macro}')
        out[key] = m.group(1)
    return out


def stage(package: Path, header: Path, dest: Path) -> None:
    """Deja en `dest` lo que flasher.spec mete dentro del .exe."""
    firmware = package / 'data' / 'firmware'
    gaps = {k: v for k, v in missing_files(firmware).items() if k != 'sensorboard'}
    if gaps:
        raise SystemExit(f'Faltan ficheros en {firmware}: {gaps}')
    secrets = read_fleet_secrets(header)
    if not secrets:
        raise SystemExit(f'{header} no trae ONOMONDO_API_KEY: no se puede comprobar '
                         'que el firmware no la lleva dentro.')
    hits = scan(firmware, secrets)
    if hits:
        raise SystemExit('NO SE EMPAQUETA: hay una clave de organizacion en '
                         + ', '.join(f'{p.parent.name}/{p.name}' for p, _ in hits))
    if dest.exists():
        shutil.rmtree(dest)
    shutil.copytree(firmware, dest / 'data' / 'firmware')
    config = json.loads((package / 'flasher_config.json').read_text(encoding='utf-8'))
    config['start_tab'] = 'wifi'
    (dest / 'flasher_config.json').write_text(json.dumps(config), encoding='utf-8')
    (dest / CREDENTIALS_FILE).write_text(
        json.dumps([read_web_credentials(header)]), encoding='utf-8')


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--paquete', type=Path, required=True)
    ap.add_argument('--credenciales', type=Path, required=True)
    args = ap.parse_args()
    staging = HERE / 'build' / 'interno_datos'
    stage(args.paquete.resolve(), args.credenciales.resolve(), staging)
    try:
        subprocess.run(
            [sys.executable, '-m', 'PyInstaller', 'flasher.spec', '--noconfirm'],
            cwd=HERE, check=True,
            env={**os.environ, 'INCUNEST_FLASHER_INTERNO': str(staging)})
    finally:
        shutil.rmtree(staging, ignore_errors=True)  # llevaba la contrasena en claro
    print(f"Listo: {HERE / 'dist' / 'IncuNest_Flasher_INTERNO.exe'} (uso interno, no publicar)")


if __name__ == '__main__':
    main()
