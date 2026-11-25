"""Run from x64 VS Developer PowerShell. Never opens hardware."""
from pathlib import Path
import subprocess
root=Path(__file__).resolve().parents[4]
out=root/'build/audio-lifecycle';out.mkdir(parents=True,exist_ok=True)
fixture=Path(__file__).resolve().parent
command=['cl.exe','/nologo','/EHsc','/std:c++17','/W0','/DTAMAPOKE_AUTHORITY_BOOT=1',
         '/DTAMAPOKE_AUTHORITY_GAMEPLAY=1',f'/I{fixture}',f'/I{root / "tools/emu"}',f'/I{root}',
         str(fixture/'lifecycle.cpp'),str(root/'gbsynth.cpp'),f'/Fe{out / "audio.exe"}']
result=subprocess.run(command,cwd=out,capture_output=True)
(out/'compile.log').write_bytes(result.stdout+result.stderr)
if result.returncode: raise SystemExit((result.stdout+result.stderr).decode(errors='replace'))
result=subprocess.run([str(out/'audio.exe')],cwd=out,capture_output=True)
(out/'run.log').write_bytes(result.stdout+result.stderr)
print((result.stdout+result.stderr).decode(errors='replace'))
raise SystemExit(result.returncode)
