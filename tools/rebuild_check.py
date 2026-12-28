"""Rebuild the source bundle in an empty workspace and optionally launch a GPU smoke test."""
from pathlib import Path
import argparse,json,os,subprocess,sys,tempfile
from archive_io import digest,unpack,version
from build import BASE,dirs,LOCAL

def environment():
    sdk,hdr,cuda=dirs()
    env=dict(os.environ,OPTIX_INCLUDE=str(sdk),CUDA_INCLUDE=str(hdr))
    for folder in (env.get('NVRTC_BIN'),LOCAL/'nvrtc_package/nvidia/cuda_nvrtc/bin',cuda/'bin'):
        if folder and any(Path(folder).glob('nvrtc64_*.dll')):
            env['NVRTC_BIN']=str(Path(folder).resolve())
            break
    else:raise FileNotFoundError('Set NVRTC_BIN to the folder with nvrtc and builtins DLLs')
    return env

def check(a):
    env=environment()
    output=BASE/'out'
    output.mkdir(exist_ok=True)
    record=dict(archive=a.source.name,sha256=digest(a.source),host_only=a.host_only)
    with tempfile.TemporaryDirectory(prefix='source build-',dir=output) as folder:
        source=unpack(a.source,Path(folder),'AcceleradNext-src')
        tag=version(source)
        record['version']=tag
        record['source_files']=sum(f.is_file() for f in source.rglob('*'))
        if any((source/d).exists() for d in ('out','release')):raise ValueError('Not a clean source tree')
        if any(f.suffix.casefold() in {'.ptx','.dll','.exe','.obj','.lib'} for f in source.rglob('*')):
            raise ValueError('Prebuilt component found')
        def run(tool,*args):
            subprocess.run([sys.executable,'-B','-X','utf8','-u','tools/'+tool+'.py',*args],
                env=env,cwd=source,stdin=subprocess.DEVNULL,check=True,timeout=1200)
        run('build','--install')
        run('package')
        portable=source/'release'/f'AcceleradNext-{tag}-win64.zip'
        run('check','--root',portable,*(('--host-only',) if a.host_only else ()))
        details=json.loads((source/'out/structure.json').read_text('utf-8'))
        if tag not in details['version']:raise RuntimeError('Stale executable')
        statuses=[p for p in details['checks'].values() if 'ray_launches' in p]
        if not statuses or any(not p['locked'] or p['ray_launches'] or p['analysis_launches'] for p in statuses):
            raise RuntimeError('Preparation guard failed')
        record.update(verified=True,executables=details['executables'],checks=len(details['checks']),
                      locked_checks=len(statuses),ray_launches=sum(x['ray_launches'] for x in statuses),
                      analysis_launches=sum(x['analysis_launches'] for x in statuses),ptx={})
        if not a.host_only:record['pipeline']=details['checks']['pipeline']
        if a.render:
            run('render_check')
            rendered=json.loads((source/'out/render.json').read_text('utf-8'))
            if not rendered['ok']:raise RuntimeError('Render checks failed')
            record['render_checks']=len(rendered['checks'])
            record['render_device']=rendered['gpu']['name']
        for file in (source/'release/AcceleradNext/bin').glob('*.ptx'):
            other=BASE/'release/AcceleradNext/bin'/file.name
            record['ptx'][file.name]={'sha256':digest(file),
              'matches_staged':digest(other)==digest(file) if other.exists() else None}
    return record

if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('--source',type=Path,default=BASE/'release'/f'AcceleradNext-{version(BASE)}-source.zip')
    p.add_argument('--host-only',action='store_true')
    p.add_argument('--output',type=Path,default=BASE/'out/source_rebuild.json')
    p.add_argument('--render',action='store_true',help='Launch real GPU rays after structural checks')
    args=p.parse_args()
    if args.render and args.host_only:p.error('--render requires a GPU')
    result=check(args)
    text=json.dumps(result,ensure_ascii=False,indent=2)
    args.output.write_text(text,encoding='utf-8')
    print(text)
