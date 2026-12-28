"""Compare existing MSVC native sketch objects. No firmware instrumentation."""
from pathlib import Path
import runpy, subprocess, sys, statistics, json
root=Path(__file__).resolve().parents[1]
sdk=Path(sys.argv[1]).resolve()
lib=sdk/'lib/x64'
emu=root/'tools/emu'
runner=runpy.run_path(str(emu/'tests/run-windows.py'))
names=runner['CORE']+runner['SKETCH']+runner['STORAGE']+[
    'wavout','boot_authority','gameplay_save','ownership','pedometer']
source=(emu/'main_sdl.cpp').read_text('utf8')
point='      render();\n    }\n    loop();'
assert source.count(point)==1
source=source.replace(point,'''      render();
      for (int batch=0;batch<5;batch++) {
        auto start=std::chrono::steady_clock::now();
        for (int frame=0;frame<100;frame++) render();
        auto elapsed=std::chrono::steady_clock::now()-start;
        printf("RENDER_US %lld\\n",(long long)std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
      }
    }
    loop();''')
results={}
for stage in ('before','after'):
    d=root/f'build/tide-{stage}/windows-native-hybrid'
    (d/'timing.cpp').write_text(source,encoding='utf8')
    subprocess.run(['cl.exe','/nologo','/W0','/O1','/utf-8','/EHsc','/std:c++17','/DNOMINMAX',
        '/DTAMAPOKE_AUTHORITY_BOOT=1','/DTAMAPOKE_AUTHORITY_GAMEPLAY=1','/FItest_config.h',
        *['/I'+str(p) for p in [root,emu,emu/'tests',emu/'tests/sim_sd',sdk/'include']],
        'timing.cpp',*[name+'.obj' for name in names],str(lib/'SDL2main.lib'),str(lib/'SDL2.lib'),
        'shell32.lib','/link','/SUBSYSTEM:CONSOLE'],cwd=d,check=True)
    results[stage]={}
    for shot in ['gameplay','mart','tide-0dt','tide-2nw','tide-3dt','tide-5nw']:
        data=subprocess.check_output([d/'timing.exe','--shot',shot,'--out','timing.ppm'],cwd=d)
        samples=[int(line.split()[1])/100 for line in data.splitlines() if line.startswith(b'RENDER_US ')]
        assert len(samples)==5
        results[stage][shot]=statistics.median(samples)
    print(stage,results[stage])
(root/'build/tide-review/host-microseconds.json').write_text(json.dumps(results,indent=2))
