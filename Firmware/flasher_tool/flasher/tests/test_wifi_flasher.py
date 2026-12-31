import pytest

import wifi_flasher
from pathlib import Path
from unittest.mock import patch, MagicMock, call

from detector import Board
from wifi_flasher import WifiBoard, flash_board_wifi, _board_from_hostname, _sn_from_hostname


@pytest.fixture(autouse=True)
def _sin_red(monkeypatch):
    # flash_board_wifi pregunta al equipo antes de subir (que credencial acepta
    # y que version lleva). Aqui no hay equipo: el orden se queda como estaba.
    monkeypatch.setattr(wifi_flasher, '_accepted_auth_first', lambda ip, seq: seq)
    monkeypatch.setattr(wifi_flasher, '_wait_until_back', lambda ip: '?')
    monkeypatch.setattr(wifi_flasher, '_FILE_CREDENTIALS', [])


@pytest.fixture
def firmware_base(tmp_path):
    for folder in ('motherboard', 'display_hmi'):
        d = tmp_path / folder
        d.mkdir()
        (d / 'firmware.bin').write_bytes(b'\xAA\xBB\xCC\xDD' * 256)
    return tmp_path


# ── _board_from_hostname ───────────────────────────────────────────────────

class TestBoardFromHostname:
    def test_motherboard_dash(self):
        assert _board_from_hostname('IncuNest-42') == Board.MOTHERBOARD

    def test_motherboard_with_local_suffix(self):
        assert _board_from_hostname('IncuNest-42.local') == Board.MOTHERBOARD

    def test_display_hmi_underscore(self):
        assert _board_from_hostname('IncuNest_Display-7') == Board.DISPLAY_HMI

    def test_display_hmi_with_local_suffix(self):
        assert _board_from_hostname('IncuNest_Display-7.local') == Board.DISPLAY_HMI

    def test_display_hmi_dash(self):
        # The spelling the HMI firmware actually advertises (WIFI_NAME).
        assert _board_from_hostname('IncuNest-Display-7') == Board.DISPLAY_HMI

    def test_display_hmi_dash_with_local_suffix(self):
        assert _board_from_hostname('IncuNest-Display-7.local') == Board.DISPLAY_HMI

    def test_display_hmi_is_case_insensitive(self):
        assert _board_from_hostname('incunest-display-7.local') == Board.DISPLAY_HMI

    def test_unknown_returns_none(self):
        assert _board_from_hostname('SomeOtherDevice') is None

    def test_empty_returns_none(self):
        assert _board_from_hostname('') is None


# ── flash_board_wifi ──────────────────────────────────────────────────────

class TestFlashBoardWifi:
    @pytest.fixture(autouse=True)
    def _credenciales_falsas(self, monkeypatch):
        # wifi_flasher lee las credenciales del ENTORNO al importarse (desde
        # eb9ded4b, que las saco del codigo porque el repositorio es publico).
        # Estos tests no se actualizaron entonces y dependian de que quien los
        # corriera tuviera las credenciales REALES exportadas: sin ellas
        # fallaban seis, y con ellas un test unitario leia secretos de verdad.
        # Aqui se fijan valores falsos directamente en el modulo --no en el
        # entorno, que ya se leyo al importar--, asi que el test es hermetico.
        # Los usuarios son los que las aserciones esperan; las contrasenas no
        # se comprueban en ningun sitio y son de pega a proposito.
        monkeypatch.setattr(wifi_flasher, '_WEB_USER', 'incunestadmin')
        monkeypatch.setattr(wifi_flasher, '_WEB_PASS', 'no-es-real-1')
        monkeypatch.setattr(wifi_flasher, '_WEB_USER_LEGACY', 'in3admin')
        monkeypatch.setattr(wifi_flasher, '_WEB_PASS_LEGACY', 'no-es-real-2')
        monkeypatch.setattr(wifi_flasher, '_get_fw_version', lambda ip: '?')

    def _ok_response(self):
        r = MagicMock()
        r.status_code = 200
        r.text = 'OK'
        return r

    def _401_response(self):
        r = MagicMock()
        r.status_code = 401
        r.text = ''
        return r

    def test_success_with_new_credentials(self, firmware_base):
        progress = []
        with patch('wifi_flasher.requests.post', return_value=self._ok_response()) as mp:
            flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, firmware_base,
                             lambda msg, pct: progress.append(pct))

        assert mp.call_count == 1
        auth = mp.call_args.kwargs['auth']
        assert auth.username == 'incunestadmin'
        assert 99 in progress

    def test_falls_back_to_old_credentials_on_401(self, firmware_base):
        with patch('wifi_flasher.requests.post',
                   side_effect=[self._401_response(), self._ok_response()]) as mp:
            flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, firmware_base,
                             lambda m, p: None)

        assert mp.call_count == 2
        auth = mp.call_args_list[1].kwargs['auth']
        assert auth.username == 'in3admin'

    def test_motherboard_falls_back_to_no_auth(self, firmware_base):
        with patch('wifi_flasher.requests.post',
                   side_effect=[self._401_response(), self._401_response(),
                                 self._401_response(), self._ok_response()]) as mp:
            flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, firmware_base,
                             lambda m, p: None)

        assert mp.call_count == 4
        assert mp.call_args_list[2].kwargs['auth'].username == 'incunest'
        assert mp.call_args_list[3].kwargs['auth'] is None

    def test_display_hmi_does_not_fall_back_to_no_auth(self, firmware_base):
        with patch('wifi_flasher.requests.post',
                   side_effect=[self._401_response()] * 3):
            with pytest.raises(RuntimeError, match='utenticaci'):
                flash_board_wifi('192.168.1.1', Board.DISPLAY_HMI, firmware_base,
                                 lambda m, p: None)

    def test_fail_response_raises_runtime_error(self, firmware_base):
        r = MagicMock(); r.status_code = 200; r.text = 'FAIL'
        with patch('wifi_flasher.requests.post', return_value=r):
            with pytest.raises(RuntimeError, match='rechaz'):
                flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, firmware_base,
                                 lambda m, p: None)

    def test_fail_reason_from_device_reaches_the_operator(self, firmware_base):
        # El firmware con la guarda de placa contesta 400 y explica el motivo:
        # ese texto es lo unico que el operario va a ver en el log.
        r = MagicMock()
        r.status_code = 400
        r.text = 'FAIL: el binario es de otra placa'
        with patch('wifi_flasher.requests.post', return_value=r):
            with pytest.raises(RuntimeError, match='otra placa'):
                flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, firmware_base,
                                 lambda m, p: None)

    def test_declares_target_board_to_the_device(self, firmware_base):
        # El dispositivo compara esto con su propia identidad y corta antes de
        # escribir en la flash si no coincide.
        with patch('wifi_flasher.requests.post', return_value=self._ok_response()) as mp:
            flash_board_wifi('192.168.1.1', Board.DISPLAY_HMI, firmware_base,
                             lambda m, p: None)
        kwargs = mp.call_args.kwargs
        assert kwargs['headers']['X-IncuNest-Board'] == 'display_hmi'
        assert kwargs['params'] == {'board': 'display_hmi'}

    def test_declares_motherboard_when_flashing_a_motherboard(self, firmware_base):
        with patch('wifi_flasher.requests.post', return_value=self._ok_response()) as mp:
            flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, firmware_base,
                             lambda m, p: None)
        assert mp.call_args.kwargs['headers']['X-IncuNest-Board'] == 'motherboard'

    def test_unexpected_response_raises_runtime_error(self, firmware_base):
        r = MagicMock(); r.status_code = 200; r.text = 'UNEXPECTED'
        with patch('wifi_flasher.requests.post', return_value=r):
            with pytest.raises(RuntimeError, match='nesperada'):
                flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, firmware_base,
                                 lambda m, p: None)

    def test_missing_firmware_raises_file_not_found(self, tmp_path):
        # Only display_hmi exists, not motherboard
        (tmp_path / 'display_hmi').mkdir()
        (tmp_path / 'display_hmi' / 'firmware.bin').write_bytes(b'\x00')
        with pytest.raises(FileNotFoundError):
            flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, tmp_path,
                             lambda m, p: None)

    def test_progress_callback_receives_99_on_success(self, firmware_base):
        progress = []
        with patch('wifi_flasher.requests.post', return_value=self._ok_response()):
            flash_board_wifi('192.168.1.1', Board.DISPLAY_HMI, firmware_base,
                             lambda msg, pct: progress.append(pct))
        assert 99 in progress


# ── _sn_from_hostname ─────────────────────────────────────────────────────

class TestSnFromHostname:
    def test_display_hmi_serial(self):
        assert _sn_from_hostname('IncuNest_Display-7') == 7

    def test_display_hmi_with_local_suffix(self):
        assert _sn_from_hostname('IncuNest_Display-0.local') == 0

    def test_display_hmi_serial_dash(self):
        assert _sn_from_hostname('IncuNest-Display-7') == 7

    def test_motherboard_serial(self):
        assert _sn_from_hostname('IncuNest-42') == 42

    def test_motherboard_with_local_suffix(self):
        assert _sn_from_hostname('IncuNest-99.local') == 99

    def test_unknown_returns_none(self):
        assert _sn_from_hostname('SomeOtherDevice') is None

    def test_empty_returns_none(self):
        assert _sn_from_hostname('') is None


# ── Discovery helpers ─────────────────────────────────────────────────────

from wifi_flasher import (
    discover_boards, _discover_mdns, _discover_subnet,
    _identify_board_type, _get_fw_version, _resolve_board,
    _board_from_declaration,
)


class TestGetFwVersion:
    def test_returns_version_on_success(self):
        r = MagicMock(); r.status_code = 200; r.json.return_value = {'version': '2.2.0'}
        with patch('wifi_flasher.requests.get', return_value=r):
            assert _get_fw_version('192.168.1.1') == '2.2.0'

    def test_returns_question_mark_on_failure(self):
        with patch('wifi_flasher.requests.get', side_effect=Exception('timeout')):
            assert _get_fw_version('192.168.1.1') == '?'

    def test_returns_question_mark_on_non_200(self):
        r = MagicMock(); r.status_code = 404
        with patch('wifi_flasher.requests.get', return_value=r):
            assert _get_fw_version('192.168.1.1') == '?'


class TestIdentifyBoardType:
    def test_display_hmi_when_get_freq_returns_200(self):
        r = MagicMock(); r.status_code = 200
        with patch('wifi_flasher.requests.get', return_value=r):
            assert _identify_board_type('192.168.1.5') == Board.DISPLAY_HMI

    def test_motherboard_when_get_freq_returns_404(self):
        r = MagicMock(); r.status_code = 404
        with patch('wifi_flasher.requests.get', return_value=r):
            assert _identify_board_type('192.168.1.6') == Board.MOTHERBOARD

    def test_returns_none_on_connection_error(self):
        with patch('wifi_flasher.requests.get', side_effect=Exception('refused')):
            assert _identify_board_type('192.168.1.7') is None


class TestBoardFromDeclaration:
    def test_display_hmi(self):
        assert _board_from_declaration({'board': 'display_hmi'}) == Board.DISPLAY_HMI

    def test_motherboard(self):
        assert _board_from_declaration({'board': 'motherboard'}) == Board.MOTHERBOARD

    def test_case_and_whitespace_tolerated(self):
        assert _board_from_declaration({'board': ' Display_HMI '}) == Board.DISPLAY_HMI

    def test_missing_field_is_none(self):
        # Firmware anterior a 2026-09-08: no declara nada.
        assert _board_from_declaration({'version': '4.0.0', 'sn': 7}) is None

    def test_unknown_value_is_none(self):
        assert _board_from_declaration({'board': 'sensorboard_v9'}) is None

    def test_non_dict_is_none(self):
        assert _board_from_declaration(['display_hmi']) is None


class TestIdentifyBoardTypePrefersDeclaration:
    def test_declaration_wins_over_endpoint_probe(self):
        # /get_fw_version dice HMI; nadie deberia llegar a sondear /get_freq.
        r = MagicMock()
        r.status_code = 200
        r.json.return_value = {'version': '4.0.0', 'board': 'display_hmi'}
        with patch('wifi_flasher.requests.get', return_value=r) as mg:
            assert _identify_board_type('192.168.1.5') == Board.DISPLAY_HMI
        assert mg.call_count == 1

    def test_falls_back_to_probe_on_old_firmware(self):
        old_fw = MagicMock()
        old_fw.status_code = 200
        old_fw.json.return_value = {'version': '3.9.0', 'sn': 7}  # sin "board"
        freq = MagicMock()
        freq.status_code = 404  # no sirve /get_freq -> motherBoard
        with patch('wifi_flasher.requests.get', side_effect=[old_fw, freq]):
            assert _identify_board_type('192.168.1.5') == Board.MOTHERBOARD


class TestResolveBoard:
    def test_probe_overrides_hostname_guess(self):
        r = MagicMock(); r.status_code = 200  # /get_freq → HMI
        with patch('wifi_flasher.requests.get', return_value=r):
            assert _resolve_board('192.168.1.5', Board.MOTHERBOARD) == Board.DISPLAY_HMI

    def test_hostname_used_when_probe_inconclusive(self):
        with patch('wifi_flasher.requests.get', side_effect=Exception('refused')):
            assert _resolve_board('192.168.1.5', Board.DISPLAY_HMI) == Board.DISPLAY_HMI


class TestDiscoverBoards:
    def _make_wifi_board(self, ip, board, hostname=''):
        return WifiBoard(ip=ip, board=board, fw_version='2.2.0', hostname=hostname)

    def test_both_scans_always_run(self):
        mb = self._make_wifi_board('192.168.1.5', Board.MOTHERBOARD)
        with patch('wifi_flasher._discover_mdns', return_value=[mb]) as mock_mdns, \
             patch('wifi_flasher._discover_subnet', return_value=[]) as mock_subnet:
            result = discover_boards(timeout_s=1.0)

        assert result == [mb]
        mock_mdns.assert_called_once()
        mock_subnet.assert_called_once()

    def test_merges_mdns_and_subnet_results(self):
        hmi = self._make_wifi_board('192.168.137.10', Board.DISPLAY_HMI, hostname='IncuNest_Display-5')
        mb = self._make_wifi_board('192.168.137.11', Board.MOTHERBOARD)
        with patch('wifi_flasher._discover_mdns', return_value=[hmi]), \
             patch('wifi_flasher._discover_subnet', return_value=[mb]):
            result = discover_boards(timeout_s=1.0)

        assert len(result) == 2
        ips = {wb.ip for wb in result}
        assert '192.168.137.10' in ips
        assert '192.168.137.11' in ips

    def test_deduplicates_same_ip_mdns_wins(self):
        mdns_entry = self._make_wifi_board('192.168.1.5', Board.MOTHERBOARD, hostname='IncuNest-3')
        subnet_entry = self._make_wifi_board('192.168.1.5', Board.MOTHERBOARD)
        with patch('wifi_flasher._discover_mdns', return_value=[mdns_entry]), \
             patch('wifi_flasher._discover_subnet', return_value=[subnet_entry]):
            result = discover_boards(timeout_s=1.0)

        assert len(result) == 1
        assert result[0].hostname == 'IncuNest-3'

    def test_empty_mdns_still_runs_subnet_scan(self):
        hmi = self._make_wifi_board('192.168.137.10', Board.DISPLAY_HMI)
        with patch('wifi_flasher._discover_mdns', return_value=[]), \
             patch('wifi_flasher._discover_subnet', return_value=[hmi]):
            result = discover_boards(timeout_s=1.0)

        assert result == [hmi]

    def test_mdns_exception_still_runs_subnet_scan(self):
        mb = self._make_wifi_board('192.168.1.1', Board.MOTHERBOARD)
        with patch('wifi_flasher._discover_mdns', side_effect=Exception('zeroconf error')), \
             patch('wifi_flasher._discover_subnet', return_value=[mb]):
            result = discover_boards(timeout_s=1.0)

        assert result == [mb]

    def test_both_empty_returns_empty_list(self):
        with patch('wifi_flasher._discover_mdns', return_value=[]), \
             patch('wifi_flasher._discover_subnet', return_value=[]):
            result = discover_boards(timeout_s=1.0)

        assert result == []


# ── Revision de motherBoard por WiFi (V18 / V19) ─────────────────────────
# Desde motherBoard 18.62.0, /get_fw_version declara "hw" (HW_NUM). Con eso el
# flasher elige motherboard/ (V18) o motherboard_hw19/ (V19). Firmware anterior
# no lo declara: se trata como V18, igual que antes; si en realidad es una V19,
# la propia placa rechaza la imagen por su marca (fw_image_tag.h).

from wifi_flasher import _hw_from_declaration, _probe_ip  # noqa: E402


class TestMotherboardRevisionOverWifi:
    @pytest.fixture(autouse=True)
    def _creds(self, monkeypatch):
        monkeypatch.setattr(wifi_flasher, '_WEB_USER', 'incunestadmin')
        monkeypatch.setattr(wifi_flasher, '_WEB_PASS', 'no-es-real-1')
        monkeypatch.setattr(wifi_flasher, '_WEB_USER_LEGACY', None)
        monkeypatch.setattr(wifi_flasher, '_WEB_PASS_LEGACY', None)
        monkeypatch.setattr(wifi_flasher, '_get_fw_version', lambda ip: '?')

    @pytest.fixture
    def base(self, tmp_path):
        for folder in ('motherboard', 'motherboard_hw19', 'display_hmi'):
            (tmp_path / folder).mkdir()
            (tmp_path / folder / 'firmware.bin').write_bytes(folder.encode())
        return tmp_path

    def _ok(self):
        r = MagicMock(); r.status_code = 200; r.text = 'OK'
        return r

    def _uploaded(self, mp):
        enc = mp.call_args.kwargs['data'].encoder
        return enc.fields['update'][1].name

    def test_hw_from_declaration(self):
        assert _hw_from_declaration({'board': 'motherboard', 'hw': 19}) == 19
        assert _hw_from_declaration({'board': 'motherboard', 'hw': '18'}) == 18
        assert _hw_from_declaration({'board': 'motherboard'}) is None
        assert _hw_from_declaration({'board': 'motherboard', 'hw': 'x'}) is None
        assert _hw_from_declaration('nope') is None

    def test_v19_uploads_the_v19_binary(self, base):
        with patch('wifi_flasher.requests.post', return_value=self._ok()) as mp:
            flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, base,
                             lambda m, p: None, hw=19)
        assert 'motherboard_hw19' in self._uploaded(mp)

    def test_without_hw_motherboard_is_v18_as_before(self, base):
        with patch('wifi_flasher.requests.post', return_value=self._ok()) as mp:
            flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, base, lambda m, p: None)
        uploaded = self._uploaded(mp)
        assert 'motherboard' in uploaded and 'motherboard_hw19' not in uploaded

    def test_unknown_hw_is_refused(self, base):
        with patch('wifi_flasher.requests.post', return_value=self._ok()):
            with pytest.raises(ValueError):
                flash_board_wifi('192.168.1.1', Board.MOTHERBOARD, base,
                                 lambda m, p: None, hw=21)

    def test_probe_keeps_declared_hw(self):
        r = MagicMock(); r.status_code = 200
        r.json.return_value = {'version': '18.62.0', 'sn': 1,
                               'board': 'motherboard', 'hw': 19}
        with patch('wifi_flasher.requests.get', return_value=r):
            wb = _probe_ip('192.168.1.5')
        assert wb.board == Board.MOTHERBOARD and wb.hw == 19


# --- Subnets to scan ------------------------------------------------------
# Real case, 2026-12-22: three link-local adapters came before the hotspot and
# the scan ran out of time without probing a single hotspot address.

def _fake_adapters(monkeypatch, adapters):
    import ifaddr
    from types import SimpleNamespace as NS
    monkeypatch.setattr(ifaddr, 'get_adapters', lambda: [
        NS(nice_name=name, ips=[NS(ip=ip) for ip in ips]) for name, ips in adapters
    ])


def test_subnets_skip_link_local_and_put_hotspot_first(monkeypatch):
    from wifi_flasher import _local_subnets
    _fake_adapters(monkeypatch, [
        ('KM-TEST Loopback', ['169.254.39.90']),
        ('Hyper-V Virtual Ethernet Adapter', ['172.26.0.1']),
        ('Intel Wi-Fi', [('fe80::1', 0, 0), '192.168.50.88']),
        ('Wi-Fi Direct Virtual Adapter', ['192.168.137.1']),
        ('Software Loopback', ['127.0.0.1']),
    ])
    assert _local_subnets() == ['192.168.137', '192.168.50', '172.26.0']


def test_subnets_keep_hyperv_when_it_is_the_only_one(monkeypatch):
    from wifi_flasher import _local_subnets
    _fake_adapters(monkeypatch, [('Hyper-V Virtual Ethernet Adapter', ['192.168.1.7'])])
    assert _local_subnets() == ['192.168.1']


# ── Credenciales, reintentos y equipo simulado ────────────────────────────

import base64
import json
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import requests

_ACCEPTED_AUTH_FIRST = wifi_flasher._accepted_auth_first


class _Equipo:
    """Servidor local que contesta como un equipo con una credencial concreta."""

    def __init__(self, user, password, cortes=0, open_index=False):
        good = 'Basic ' + base64.b64encode(f'{user}:{password}'.encode()).decode()
        self.subidas = []
        self.version = '1.0.0'
        equipo = self

        class H(BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'

            def log_message(self, *a):
                pass

            def _send(self, code, body=b''):
                self.send_response(code)
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_GET(self):
                if self.path == '/get_fw_version':
                    self._send(200, json.dumps({'version': equipo.version}).encode())
                elif open_index or self.headers.get('Authorization') == good:
                    self._send(200, b'pagina')
                else:
                    self._send(401)

            def do_POST(self):
                left = int(self.headers['Content-Length'])
                while left > 0:
                    left -= len(self.rfile.read(min(left, 65536)))
                ok = self.headers.get('Authorization') == good
                equipo.subidas.append(ok)
                if len(equipo.subidas) <= cortes:
                    self.close_connection = True
                    self.connection.close()
                    return
                self._send(200 if ok else 401, b'OK' if ok else b'')

        self.srv = ThreadingHTTPServer(('127.0.0.1', 0), H)
        self.srv.handle_error = lambda *a: None
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.ip = f'127.0.0.1:{self.srv.server_port}'


class TestCredencialesYReintentos:
    @pytest.fixture(autouse=True)
    def _setup(self, monkeypatch):
        for name in ('_WEB_USER', '_WEB_PASS', '_WEB_USER_LEGACY', '_WEB_PASS_LEGACY'):
            monkeypatch.setattr(wifi_flasher, name, None)
        monkeypatch.setattr(wifi_flasher, '_accepted_auth_first', _ACCEPTED_AUTH_FIRST)
        monkeypatch.setattr(wifi_flasher, '_FILE_CREDENTIALS', [('a', 'no-es-real')])

    @pytest.mark.parametrize('board', [Board.MOTHERBOARD, Board.DISPLAY_HMI])
    @pytest.mark.parametrize('cred', [('a', 'no-es-real'), ('incunest', 'changeme')])
    def test_encuentra_la_credencial_con_una_sola_subida(self, firmware_base, board, cred):
        eq = _Equipo(*cred)
        flash_board_wifi(eq.ip, board, firmware_base, lambda m, p: None)
        assert eq.subidas == [True]

    def test_si_la_pagina_no_pide_credencial_prueba_todas_en_update(self, firmware_base):
        eq = _Equipo('incunest', 'changeme', open_index=True)
        flash_board_wifi(eq.ip, Board.DISPLAY_HMI, firmware_base, lambda m, p: None)
        assert eq.subidas == [False, True]

    def test_reintenta_si_se_corta_la_red(self, firmware_base):
        eq = _Equipo('a', 'no-es-real', cortes=2)
        msgs = []
        flash_board_wifi(eq.ip, Board.DISPLAY_HMI, firmware_base, lambda m, p: msgs.append(m))
        assert len(eq.subidas) == 3
        assert any('intento 2 de 3' in m for m in msgs)

    def test_se_rinde_tras_los_intentos(self, firmware_base):
        eq = _Equipo('a', 'no-es-real', cortes=99)
        with pytest.raises(RuntimeError, match='3 intentos'):
            flash_board_wifi(eq.ip, Board.DISPLAY_HMI, firmware_base, lambda m, p: None)
        assert len(eq.subidas) == 3

    def test_corte_con_version_nueva_es_exito(self, firmware_base, monkeypatch):
        eq = _Equipo('a', 'no-es-real', cortes=99)
        monkeypatch.setattr(wifi_flasher, '_wait_until_back', lambda ip: '2.0.0')
        flash_board_wifi(eq.ip, Board.DISPLAY_HMI, firmware_base, lambda m, p: None)
        assert len(eq.subidas) == 1

    def test_contrasena_desconocida_no_se_reintenta(self, firmware_base):
        eq = _Equipo('otro', 'otra')
        with pytest.raises(RuntimeError, match='ninguna credencial') as e:
            flash_board_wifi(eq.ip, Board.DISPLAY_HMI, firmware_base, lambda m, p: None)
        assert eq.subidas == [False, False]
        assert 'INTERNO' not in str(e.value)

    def test_sin_credenciales_privadas_dice_que_usar(self, firmware_base, monkeypatch):
        monkeypatch.setattr(wifi_flasher, '_FILE_CREDENTIALS', [])
        eq = _Equipo('otro', 'otra')
        with pytest.raises(RuntimeError, match='INTERNO'):
            flash_board_wifi(eq.ip, Board.DISPLAY_HMI, firmware_base, lambda m, p: None)

    def test_no_repite_credenciales(self, monkeypatch):
        monkeypatch.setattr(wifi_flasher, '_WEB_USER_LEGACY', 'incunest')
        monkeypatch.setattr(wifi_flasher, '_WEB_PASS_LEGACY', 'changeme')
        seq = wifi_flasher._auth_sequence(Board.DISPLAY_HMI)
        assert [a.username for a in seq] == ['incunest', 'a']

    def test_lee_el_fichero_empaquetado_y_gana_el_de_al_lado(self, tmp_path, monkeypatch):
        dentro, fuera = tmp_path / 'mei', tmp_path / 'exe'
        dentro.mkdir(); fuera.mkdir()
        monkeypatch.setattr(sys, 'frozen', True, raising=False)
        monkeypatch.setattr(sys, '_MEIPASS', str(dentro), raising=False)
        monkeypatch.setattr(sys, 'executable', str(fuera / 'f.exe'))
        assert wifi_flasher._load_file_credentials() == []
        (dentro / 'web_credentials.json').write_text('[{"user":"d","password":"1"}]')
        assert wifi_flasher._load_file_credentials() == [('d', '1')]
        (fuera / 'web_credentials.json').write_text('roto')
        assert wifi_flasher._load_file_credentials() == [('d', '1')]
        (fuera / 'web_credentials.json').write_text('[{"user":"f","password":"2"}]')
        assert wifi_flasher._load_file_credentials() == [('f', '2')]
