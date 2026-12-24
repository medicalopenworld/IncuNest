"""Downloading the latest GitHub release: all or nothing, clear messages.

The flasher downloads the release on startup by default (and on demand with
the "Descargar última release" button), so these are the cases a factory run
actually meets: no binaries in the release, a download cut halfway, and a
release without the SensorBoard (not fitted yet, not published).
"""
import hashlib
import json

import pytest

import updater
from updater import download_latest, fetch_latest_release, release_has_binaries

_RELEASE_BYTES = b'RELEASE FIRMWARE'
_LOCAL_BYTES = b'LOCAL FIRMWARE'


@pytest.fixture
def firmware_base(tmp_path):
    for folder in ('motherboard', 'motherboard_hw19', 'display_hmi', 'sensorboard'):
        (tmp_path / folder).mkdir()
        for name in ('firmware.bin', 'partitions.bin', 'bootloader.bin'):
            (tmp_path / folder / name).write_bytes(_LOCAL_BYTES)
    (tmp_path / 'manifest.json').write_text('{"release": "v1.0", "files": {}}')
    return tmp_path


def _install_release(monkeypatch, asset_names, fail_on=None, bad_checksum=None):
    """Fake GitHub release carrying asset_names (plus manifest.json)."""
    digest = hashlib.sha256(_RELEASE_BYTES).hexdigest()
    files = {name: digest for name in asset_names}
    if bad_checksum:
        files[bad_checksum] = '0' * 64
    manifest_bytes = json.dumps({"release": "v2.0", "files": files}).encode()
    assets = [{"name": "manifest.json", "browser_download_url": "http://x/manifest.json"}]
    assets += [{"name": n, "browser_download_url": f"http://x/{n}"} for n in asset_names]
    monkeypatch.setattr(updater, '_fetch_json',
                        lambda url: {"tag_name": "v2.0", "assets": assets})

    def fetch_bytes(url, progress_cb=None, asset_name=""):
        if url.endswith('manifest.json'):
            return manifest_bytes
        if fail_on and url.endswith(fail_on):
            return None
        return _RELEASE_BYTES
    monkeypatch.setattr(updater, '_fetch_bytes', fetch_bytes)


def _published_assets():
    """What release.yml publishes today: everything but the SensorBoard."""
    return [n for n in updater._ASSET_MAP if not n.startswith('sensorboard_')]


def _collect_logs():
    logs = []
    return logs, lambda msg, level: logs.append((level, msg))


def test_cut_download_leaves_every_file_untouched(firmware_base, monkeypatch):
    # The last motherboard_hw19 asset fails after the V18 ones were fetched.
    _install_release(monkeypatch, _published_assets(),
                     fail_on='motherboard_hw19_firmware.bin')
    logs, log_cb = _collect_logs()

    assert download_latest(firmware_base, log_cb=log_cb) is False

    for folder in ('motherboard', 'motherboard_hw19', 'display_hmi'):
        for name in ('firmware.bin', 'partitions.bin', 'bootloader.bin'):
            assert (firmware_base / folder / name).read_bytes() == _LOCAL_BYTES
    manifest = json.loads((firmware_base / 'manifest.json').read_text())
    assert manifest['release'] == 'v1.0'
    assert any(level == 'error' and 'motherboard_hw19_firmware.bin' in msg
               for level, msg in logs)


def test_bad_checksum_leaves_every_file_untouched(firmware_base, monkeypatch):
    _install_release(monkeypatch, _published_assets(),
                     bad_checksum='display_hmi_firmware.bin')

    assert download_latest(firmware_base) is False

    assert (firmware_base / 'motherboard' / 'firmware.bin').read_bytes() == _LOCAL_BYTES


def test_release_without_binaries_says_so(firmware_base, monkeypatch):
    monkeypatch.setattr(updater, '_fetch_json',
                        lambda url: {"tag_name": "Old_Release", "assets": []})
    logs, log_cb = _collect_logs()

    assert download_latest(firmware_base, log_cb=log_cb) is False

    assert any(level == 'error' and 'Old_Release' in msg and 'no trae binarios' in msg
               for level, msg in logs)


def test_offline_says_so(firmware_base, monkeypatch):
    monkeypatch.setattr(updater, '_fetch_json', lambda url: None)
    logs, log_cb = _collect_logs()

    assert download_latest(firmware_base, log_cb=log_cb) is False
    assert fetch_latest_release() == (None, False)
    assert any(level == 'error' and 'GitHub' in msg for level, msg in logs)


def test_missing_sensorboard_is_not_an_error(firmware_base, monkeypatch):
    _install_release(monkeypatch, _published_assets())
    logs, log_cb = _collect_logs()

    assert download_latest(firmware_base, log_cb=log_cb) is True

    assert not [msg for level, msg in logs if level == 'error']
    assert any(level == 'info' and 'sensorboard' in msg for level, msg in logs)
    # The local SensorBoard binaries stay where they were.
    assert (firmware_base / 'sensorboard' / 'firmware.bin').read_bytes() == _LOCAL_BYTES
    assert (firmware_base / 'motherboard_hw19' / 'firmware.bin').read_bytes() == _RELEASE_BYTES
    manifest = json.loads((firmware_base / 'manifest.json').read_text())
    assert manifest['release'] == 'v2.0'


def test_missing_required_asset_is_still_an_error(firmware_base, monkeypatch):
    assets = [n for n in _published_assets() if n != 'display_hmi_partitions.bin']
    _install_release(monkeypatch, assets)
    logs, log_cb = _collect_logs()

    download_latest(firmware_base, log_cb=log_cb)

    assert any(level == 'error' and 'display_hmi_partitions.bin' in msg
               for level, msg in logs)


def test_release_has_binaries():
    assert release_has_binaries({"assets": [{"name": "manifest.json"}]})
    assert not release_has_binaries({"assets": [{"name": "notes.txt"}]})
    assert not release_has_binaries({})
