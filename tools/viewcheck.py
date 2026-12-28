"""Check the installed viewer's hidden controls and session handshakes. No F5."""
from pathlib import Path
from imports import clean_env,BASE
import json, subprocess, argparse, tempfile, shutil, zipfile
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--root',type=Path,default=BASE/'release/AcceleradNext')
    p.add_argument('--output',type=Path,default=BASE/'out/interface.json')
    a=p.parse_args()
    (BASE/'out').mkdir(exist_ok=True)
    env=clean_env()
    result={}
    with tempfile.TemporaryDirectory(dir=BASE/'out',prefix='viewer test-') as folder:
        work=Path(folder)
        root=work/'AcceleradNext'
        if a.root.suffix.lower()=='.zip':
            from archive_io import unpack
            root=unpack(a.root,work)
        else:
            shutil.copytree(a.root,root,ignore=shutil.ignore_patterns('cache','diagnostics','results'))
        cmd=root/'bin/AcceleradRT.exe'
        frozen=work/'example.oct'
        with frozen.open('wb') as f:
            subprocess.run([root/'bin/oconv.exe','-f','office.rad','sky.rad'],stdout=f,env=env,
                stdin=subprocess.DEVNULL,check=True,cwd=root/'examples',timeout=20)
        jobs={'empty':(),'.rif':(root/'examples/office.rif',),'.rad':(root/'examples/office.rad',),'.oct':(frozen,)}
        counts={'.rif':2}
        jobs['studio']=(root/'examples/studio.rif',)
        counts['studio']=2
        example_count=len(list((root/'examples').glob('*.rif')))
        for key,args in jobs.items():
            run=subprocess.run([cmd,'--check-interface',*args],cwd=work,env=env,
                 capture_output=True,stdin=subprocess.DEVNULL,timeout=300,creationflags=subprocess.CREATE_NO_WINDOW)
            if run.returncode:raise ValueError(f'{key} {run.returncode} {run.stderr[-600:]!r}')
            item=json.loads(run.stdout)
            if item['viewer_session']!=bool(args) or item['interface']!='ready' or item['ray_launches']:
                raise ValueError(item)
            if item['analysis_launches'] or bool(item['locked'])!=bool(args):raise ValueError(item)
            if item['example_projects']!=example_count or item['views']!=counts.get(key,0):
                raise ValueError(f'{key}: wrong menu count or view count: {item}')
            result[key]=item
            print(key,item,flush=True)
    a.output.write_text(json.dumps(result,indent=2),encoding='utf-8')
if __name__=='__main__':main()
