"""Compile frozen scene descriptions and inspect them without launching rays."""
import argparse, json, os, re, shlex, subprocess, tempfile
from pathlib import Path
BASE=Path(__file__).resolve().parents[1]
RENDERS=BASE/'external'/'renders'
def clean_env():
    env={k:v for k,v in os.environ.items() if not k.upper().startswith(('RAY','CUDA','OPTIX','ACCELERAD'))}
    env['PATH']=str(Path(os.environ['SystemRoot'])/'System32')
    return env
def read_rif(path):
    # Only extract scene inputs, never execute a RIF renderer, post-process or filter.
    text=re.sub(r'\\\s*\r?\n',' ',path.read_text(encoding='latin-1'))
    inputs=[]
    for line in text.splitlines():
        m=re.match(r'^\s*(?:mat|materials?|scene|illum)\s*=\s*(.*)$',line)
        if not m:continue
        for a in shlex.split(m[1],comments=True):
            if a.startswith('!') and not a.startswith('!xform '):raise ValueError(a)
            inputs.append(a)
    return inputs
def inspect(folder,programs,inputs,tmp,flag='--inspect',opts=()):
    env=clean_env()
    def decode(x):return x.decode('mbcs',errors='replace').strip()
    def run(cmd,stdout=subprocess.PIPE):
        return subprocess.run(cmd,stdout=stdout,cwd=folder,stderr=subprocess.PIPE,stdin=subprocess.DEVNULL,
                              env=env,timeout=150)
    with tmp.open('wb') as fp:
        stage=run([programs/'oconv.exe','-f',*inputs],fp)
    if stage.returncode:
        return dict(stage='oconv-error',rc=stage.returncode,error=decode(stage.stderr)[-600:])
    r=run([programs/'accelerad_rtrace.exe',flag,*opts,tmp])
    if r.returncode:
        return dict(stage='scene-error',rc=r.returncode,error=decode(r.stderr)[-600:])
    info=json.loads(r.stdout)
    if info['ray_launches']!=0:raise RuntimeError("Unexpected trace")
    if r.stderr:info['notes']=decode(r.stderr)[-600:]
    return info
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--renders',type=Path,default=RENDERS)
    p.add_argument('--bin',type=Path,default=BASE/'out/bin')
    p.add_argument('--output',type=Path,default=BASE/'out/imports.json')
    p.add_argument('--prepare',action='store_true')
    p.add_argument('names',nargs='*')
    a=p.parse_args()
    (BASE/'out').mkdir(exist_ok=True)
    folder=a.renders.resolve()
    paths=sorted(folder.glob('*.rif'))
    if not paths:p.error("No reference scene definitions")
    results={}
    with tempfile.TemporaryDirectory(prefix='imports-',dir=BASE/'out') as folder_temp:
        for path in paths:
            if a.names and path.stem not in a.names:continue
            inputs=read_rif(path)
            result=inspect(folder,a.bin.resolve(),inputs,Path(folder_temp)/'scene.oct',
                           '--prepare' if a.prepare else '--inspect')
            results[path.stem]=result
            print(path.stem,result['stage'],result.get('triangles',''),result.get('error','')[-160:],flush=True)
    a.output.write_text(json.dumps(results,ensure_ascii=False,indent=2),encoding='utf-8')
    passed=sum(not r['stage'].endswith('error') for r in results.values())
    print(f"{passed}/{len(results)} scene descriptions accepted. No ray launches.")
    return int(passed!=len(results))
if __name__=='__main__':raise SystemExit(main())
