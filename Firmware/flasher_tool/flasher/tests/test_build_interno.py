import json

import pytest

import build_interno
from flasher import FIRMWARE_FOLDERS, required_files

CLAVE = 'onok_de_pega.0123456789'


@pytest.fixture
def paquete(tmp_path):
    for folder, board in FIRMWARE_FOLDERS:
        d = tmp_path / 'pkg' / 'data' / 'firmware' / folder
        d.mkdir(parents=True)
        for name in required_files(board):
            (d / name).write_bytes(b'\x00' * 16)
    (tmp_path / 'pkg' / 'flasher_config.json').write_text('{"solo_motherboard": true}')
    return tmp_path / 'pkg'


@pytest.fixture
def header(tmp_path):
    h = tmp_path / 'Credentials.h'
    h.write_text('#define WEB_SERVER_USERNAME "u"\n#define WEB_SERVER_PASSWORD "p"\n'
                 f'#define ONOMONDO_API_KEY "{CLAVE}"\n')
    return h


def test_prepara_firmware_configuracion_y_contrasena(paquete, header, tmp_path):
    out = tmp_path / 'out'
    build_interno.stage(paquete, header, out)
    assert (out / 'data' / 'firmware' / 'motherboard_hw19' / 'firmware.bin').is_file()
    assert json.loads((out / 'web_credentials.json').read_text()) == [{'user': 'u', 'password': 'p'}]
    assert json.loads((out / 'flasher_config.json').read_text()) == {
        'solo_motherboard': True, 'start_tab': 'wifi'}


def test_se_niega_con_la_clave_de_las_sim_dentro(paquete, header, tmp_path):
    fw = paquete / 'data' / 'firmware' / 'motherboard' / 'firmware.bin'
    fw.write_bytes(b'xx' + CLAVE.encode() + b'xx')
    with pytest.raises(SystemExit, match='NO SE EMPAQUETA') as e:
        build_interno.stage(paquete, header, tmp_path / 'out')
    assert CLAVE not in str(e.value)
    assert not (tmp_path / 'out').exists()


def test_se_niega_si_no_puede_comprobar_la_clave(paquete, header, tmp_path):
    header.write_text('#define WEB_SERVER_USERNAME "u"\n#define WEB_SERVER_PASSWORD "p"\n')
    with pytest.raises(SystemExit, match='no se puede comprobar'):
        build_interno.stage(paquete, header, tmp_path / 'out')


def test_se_niega_si_falta_firmware(paquete, header, tmp_path):
    (paquete / 'data' / 'firmware' / 'motherboard_hw19' / 'firmware.bin').unlink()
    with pytest.raises(SystemExit, match='Faltan'):
        build_interno.stage(paquete, header, tmp_path / 'out')
