"""Run in x64 VS Developer PowerShell; uses installed SensorLib and MSVC ASan."""
import argparse
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--sensorlib', required=True, type=Path, help='Installed SensorLib src directory')
args = parser.parse_args()
root = Path(__file__).resolve().parents[4]
out = root / 'build/hybrid-bootfix-2026-11-18/sensorlib'
out.mkdir(parents=True, exist_ok=True)
source = root / 'tools/emu/tests/sensorlib/qmi8658_driver.cpp'
driver = args.sensorlib / 'sensor/imu/qmi8658/SensorQMI8658.cpp'
for old in (True, False):
    name = 'old-abi' if old else 'fixed-abi'
    build = out / name
    build.mkdir(exist_ok=True)
    command = ['cl.exe', '/nologo', '/EHsc', '/std:c++17', '/Zc:__cplusplus',
               '/fsanitize=address', '/Zi', '/DINPUT=0', '/DLOW=0', f'/I{root}', f'/I{args.sensorlib}',
               str(source), str(driver), f'/Fo{build}/', f'/Fe{build / "driver.exe"}']
    if old:
        command.append('/DTAMAPOKE_REPRO_OLD_QMI_ABI=1')
    result = subprocess.run(command, cwd=build, capture_output=True)
    (build / 'compile.log').write_bytes(result.stdout + result.stderr)
    if old:
        # MSVC diagnoses the conflicting class definitions at link time. Xtensa
        # accepts the weak/strong mixture; the matching release ELF proves the
        # resulting out-of-vtable dispatch to 0x503c2814.
        assert result.returncode and b'LNK2005' in result.stdout + result.stderr
        print('PASS: deprecated-header/current-driver class conflict rejected by MSVC linker')
        continue
    if result.returncode:
        raise SystemExit((result.stdout + result.stderr).decode(errors='replace'))
    result = subprocess.run([str(build / 'driver.exe')], cwd=build, capture_output=True)
    log = result.stdout + result.stderr
    (build / 'run.log').write_bytes(log)
    assert result.returncode == 0, log.decode(errors='replace')
    print(log.decode(errors='replace'))
