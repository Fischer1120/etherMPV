"""Make non-system Mach-O dependencies of the staged app relocatable."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

app=Path(sys.argv[1]).resolve()
fw=app/'Contents/Frameworks'
fw.mkdir(exist_ok=True)
main=app/'Contents/MacOS/etherMPV'
queue=[main]+[p for p in fw.glob('*.dylib') if p.is_file()]
seen=set()
def cmd(*args):
    return subprocess.check_output(args,text=True).splitlines()

while queue:
    path=queue.pop()
    if path.resolve() in seen:
        continue
    if app not in path.resolve().parents:
        raise ValueError(path)
    seen.add(path.resolve())
    args=[]
    deps=[s.strip().split(' (compatibility version')[0] for s in cmd('otool','-L',path)[1:]]
    if path!=main:
        deps=deps[1:]
        args+=['-id','@executable_path/../Frameworks/'+path.name]
    for dep in deps:
        if dep.startswith(('/System/','/usr/lib/')):
            continue
        if dep.startswith('@'):
            if dep.startswith('@rpath/') and not (fw/dep[7:]).exists():
                name=Path(dep).name
                candidates=[Path(root)/name for root in ('/opt/homebrew/lib','/usr/local/lib')]
                original=next((p for p in candidates if p.is_file()),None)
                if not original:
                    raise ValueError(f'{path.name} cannot resolve {dep}')
                shutil.copy2(original,fw/name)
                queue.append(fw/name)
            continue
        original=Path(dep)
        dest=fw/original.name
        if not dest.exists():
            shutil.copy2(original,dest)
        queue.append(dest)
        args+=['-change',dep,'@executable_path/../Frameworks/'+original.name]
    lines=cmd('otool','-l',path)
    for i,line in enumerate(lines):
        if line.strip()=='cmd LC_RPATH':
            rpath=lines[i+2].strip().split(' (offset')[0][5:]
            if rpath.startswith(('/Users/','/opt/homebrew/','/private/tmp/')):
                args+=['-delete_rpath',rpath]
    if path==main and not any('@executable_path/../Frameworks (offset' in line for line in lines):
        args+=['-add_rpath','@executable_path/../Frameworks']
    if args:
        path.chmod(path.stat().st_mode|0o200)
        cmd('install_name_tool',*args,path)
print('Checked',len(seen),'Mach-O images')
