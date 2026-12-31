"""The INTERNO .exe never replaces its own firmware with the public release."""
import sys

import main


def _freeze(monkeypatch, tmp_path):
    inside, beside = tmp_path / 'mei', tmp_path / 'exe'
    (inside / 'data' / 'firmware').mkdir(parents=True)
    beside.mkdir()
    monkeypatch.setattr(sys, 'frozen', True, raising=False)
    monkeypatch.setattr(sys, '_MEIPASS', str(inside), raising=False)
    monkeypatch.setattr(sys, 'executable', str(beside / 'f.exe'))
    return beside


def test_firmware_inside_the_exe_is_bundled(tmp_path, monkeypatch):
    _freeze(monkeypatch, tmp_path)
    assert main.firmware_is_bundled()


def test_a_data_folder_beside_the_exe_wins(tmp_path, monkeypatch):
    beside = _freeze(monkeypatch, tmp_path)
    (beside / 'data' / 'firmware').mkdir(parents=True)
    assert not main.firmware_is_bundled()


def test_running_from_source_is_not_bundled():
    assert not main.firmware_is_bundled()
