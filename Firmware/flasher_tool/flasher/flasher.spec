import os

block_cipher = None

from PyInstaller.utils.hooks import collect_data_files

# Carpeta que prepara build_interno.py: firmware, configuracion y contrasenas
# que van DENTRO del .exe. Sin ella sale el .exe de siempre, sin nada privado.
INTERNO = os.environ.get('INCUNEST_FLASHER_INTERNO')
interno_datas = [
    (os.path.join(INTERNO, 'data', 'firmware'), os.path.join('data', 'firmware')),
    (os.path.join(INTERNO, 'flasher_config.json'), '.'),
    (os.path.join(INTERNO, 'web_credentials.json'), '.'),
] if INTERNO else []

a = Analysis(
    ['main.py'],
    pathex=['.'],
    binaries=[],
    datas=[
        ('logo/IncuNest_logo.png', 'logo'),
        ('logo/IncuNest_icon.ico', 'logo'),
        ('logo/IncuNest_icon.png', 'logo'),
    ] + collect_data_files('esptool') + interno_datas,
    hiddenimports=[
        'esptool',
        'esptool.cmds',
        'esptool.loader',
        'esptool.targets',
        'esptool.targets.esp32s3',
        'esptool.targets.esp32',
        'esptool.util',
        'esptool.bin_image',
        'esptool.reset',
        'esptool.config',
        'serial',
        'serial.tools',
        'serial.tools.list_ports',
        'serial.tools.list_ports_windows',
        'PIL',
        'PIL.Image',
        'PIL.ImageTk',
        'requests',
        'requests.adapters',
        'requests.auth',
        'urllib3',
        'urllib3.util',
        'zeroconf',
        'zeroconf._utils',
        'zeroconf._dns',
        'zeroconf._services',
        'zeroconf._services.browser',
        'zeroconf._handlers',
        'ifaddr',
        'requests_toolbelt',
        'hotspot',
        'winrt',
        'winrt.windows.networking.connectivity',
        'winrt.windows.networking.networkoperators',
        'winrt.windows.foundation',
        'winrt._winrt',
    ],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=[],
    win_no_prefer_redirects=False,
    win_private_assemblies=False,
    cipher=block_cipher,
    noarchive=False,
)

pyz = PYZ(a.pure, a.zipped_data, cipher=block_cipher)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.zipfiles,
    a.datas,
    [],
    # Otro nombre a proposito: el .exe interno no se versiona ni se publica.
    name='IncuNest_Flasher_INTERNO' if INTERNO else 'IncuNest_Flasher',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    upx_exclude=[],
    # Con TEMP=C:\WINDOWS\TEMP (sin permiso para listarla) Tcl no encuentra su
    # init.tcl y el programa no arranca: se fija la carpeta del usuario.
    runtime_tmpdir='%LOCALAPPDATA%\\Temp',
    console=False,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
    icon='logo/IncuNest_icon.ico',
)
