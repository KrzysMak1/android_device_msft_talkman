"""Compile only the two local HAL sources with the existing Android target flags."""
import pathlib, shlex, subprocess, sys
top = pathlib.Path(__file__).resolve().parents[6]
local = str(pathlib.Path('device/camera').resolve())
for name in ['QCamera3HWI','talkman_arc_hal']:
    src = 'device/msft/talkman/camera/QCamera2/HAL3/'+name+'.cpp'
    rule = subprocess.check_output(['rg','-F','-m1','-A3','description = target thumb C++: camera.msm8992_32 <= '+src,
                                    'out/build-lineage_talkman.ninja'],cwd=top,text=True)
    command = shlex.split(rule.split(' command = ')[1])[2]
    args = shlex.split(command.split(' -MD ')[0])[1:]
    assert args[0].endswith('/clang++') and '-c' in args and '-o' not in args
    args = [s.replace('device/msft/talkman/camera',local) for s in args]
    subprocess.run(args + ['-o',sys.argv[1]+'/'+name+'.o',src.replace('device/msft/talkman/camera',local)],cwd=top,check=True)
    print('PASS ARM32',name)
