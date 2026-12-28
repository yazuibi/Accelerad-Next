"""Packaging and scene-translation checks. No renderer is called in launch mode."""
from pathlib import Path
import argparse,hashlib,json,shutil,struct,subprocess,tempfile,zipfile
from imports import BASE, RENDERS, clean_env, inspect, read_rif

TOOLS=('rtrace','rpict','rcontrib','rfluxmtx')
SYSTEM={'advapi32','cfgmgr32','comctl32','comdlg32','gdi32','kernel32','shell32','user32','ws2_32'}
def require(condition,message):
    if not condition:raise ValueError(message)
def pe(file):
    """List normal imports and reject non-AMD64 or malformed Windows binaries."""
    data=file.read_bytes()
    def unpack(fmt,pos):return struct.unpack_from('<'+fmt,data,pos)
    start=unpack('I',0x3c)[0]
    require(data[start:start+4]==b'PE\0\0',str(file))
    machine,n=unpack('HH',start+4)
    opt=start+24
    require(machine==0x8664 and unpack('H',opt)[0]==523,'amd64 required')
    sec=opt+unpack('H',start+20)[0]
    def offset(rva):
        for i in range(n):
            v,sz,raw=unpack('III',sec+40*i+12)
            if v<=rva<v+sz:return raw+rva-v
        raise ValueError(f'unmapped RVA {rva} in {file}')
    cursor=offset(unpack('I',opt+120)[0])
    result=set()
    while True:
        name=unpack('I',cursor+12)[0]
        if not name:return result
        a=offset(name)
        result.add(data[a:data.index(b'\0',a)].decode('ascii').lower().removesuffix('.dll'))
        cursor+=20
def run(root,temp,a):
    env=clean_env()
    programs=root/'bin'
    report={'mode':'structural, no renderer launches','checks':{},'upstream':{}}
    exe=sorted(programs.glob('*.exe'))
    deps=set().union(*(pe(f) for f in exe))
    require(not deps-SYSTEM,f'unexpected import {deps-SYSTEM}')
    require(all((root/f).is_file() for f in ['bin/engine.ptx','bin/ambient.ptx',
              'bin/AcceleradRT.exe','lib/rayinit.cal','lib/reinhart.cal','lib/helvet.fnt',
              'lib/WINDOW6BSDFt.xml','Start.cmd','notices/Accelerad.txt','Render-Example.cmd','examples/studio.rif','README.md','LICENSE','License.txt']),'incomplete install')
    report.update(executables=len(exe),imports=sorted(deps))
    print('AMD64',len(exe),'executables, system imports only',flush=True)
    def command(key,name,args,expect=True,pipe=subprocess.PIPE,cwd=temp):
        if name in TOOLS:
            require(set(args)&{'--version','--help','--gpu-check','--inspect','--prepare','-defaults'},'unsafe renderer command')
            name='accelerad_'+name
        else:require(name in ('oconv','accelerad_gpu'),'unexpected command')
        cmd=[programs/(name+'.exe'),*args]
        p=subprocess.run(cmd,stdin=subprocess.DEVNULL,stdout=pipe,stderr=subprocess.PIPE,cwd=cwd,
                         env=env,timeout=300)
        msg=p.stderr.decode('mbcs','replace').strip()
        require(not bool(p.returncode)==expect,f'{key}, rc {p.returncode}: {msg[-600:]}')
        if not expect:require(0<p.returncode<128 and msg,f'{key}: crash instead of clean rejection')
        report['checks'][key]=dict(returncode=p.returncode,expected_success=expect)
        if msg: report['checks'][key]['messages']=msg[-240:]
        return p.stdout
    def metadata(key,name,*args):
        raw=command(key,name,list(args))
        info=json.loads(raw)
        require(info['ray_launches']==info['analysis_launches']==0 and info['locked'],key)
        if 'triangle_gas' in info:
            built='--prepare' in args or '--check' in args
            require(bool(info['triangle_gas'])==bool(built and info['triangles']),key+' triangle buffer')
            require(bool(info['curve_gas'])==bool(built and info['analytic']),key+' analytical buffer')
            require(bool(info['instance_as'])==bool(info['curve_gas']),key+' instance buffer')
        if name in TOOLS:
            require(info['stage']==('inspect' if '--inspect' in args else 'gpu-ready'),key)
        report['checks'][key].update(info)
        return info
    def freeze(key,cwd,*files):
        dst=temp/(key+'.oct')
        with dst.open('wb') as f:command(key,'oconv',['-f',*files],pipe=f,cwd=cwd)
        require(dst.stat().st_size>50,key)
        return dst
    for name in ('accelerad_gpu',*TOOLS):
        version=command('version-'+name,name,['--version'])
        require(version.startswith(b'Accelerad Next'),name)
        command('help-'+name,name,['--help'])
    report['version']=version.decode('ascii').strip()
    for name in TOOLS[:3]:
        require(command('defaults-'+name,name,['-defaults']),name)
    if not a.host_only:
        print('Preparing OptiX pipeline...',flush=True)
        gpu=metadata('pipeline','accelerad_gpu','--device','0','--validate-api','--check')
        require(gpu['pipeline']==gpu['ambient']=='ready','GPU components unavailable')
        cards=metadata('all-devices','accelerad_gpu','--check-all')
        require(cards['visible']==cards['ready']==len(cards['devices'])>0 and cards['ok'],'Missing GPU programs')
        for card in cards['devices']:
            require(card['triangle_gas'] and card['curve_gas'] and card['instance_as'] and card['ok'],'GPU preparation incomplete')
            require(not card['ray_launches'] and not card['analysis_launches'] and card['locked'],'Unexpected GPU execution')
        command('invalid-device','accelerad_gpu',['--device','65535','--check'],expect=False)
        print(gpu['selected'],flush=True)
        def launcher(folder):
            return subprocess.run(['cmd.exe','/d','/c','Check-GPU.cmd','--quiet'],cwd=folder,env=env,
                                  stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=360)
        # Test on a disposable copy only. Never run the report directly in the original tree.
        batch=launcher(root)
        require(batch.returncode==0,'Portable diagnostic failed '+batch.stderr.decode('utf8','replace')[-250:])
        reports=list((root/'diagnostics').glob('AcceleradNext-GPU-*.json'))
        require(len(reports)==1,'Missing diagnostic report')
        check=json.loads(reports[0].read_bytes())
        require(check['ok'] and check['locked'] and check['ready']==cards['ready'] and
                check['ray_launches']==0 and check['analysis_launches']==0,'Unexpected device status')
        report['checks']['double-click-report']=check
        src=programs/'engine.ptx'
        missing=src.with_suffix('.hold')
        src.rename(missing)
        try:
            raw=command('missing-module','accelerad_gpu',['--check-all'],expect=False)
            check=json.loads(raw)
            require(not check['ok'] and check['ready']==0 and check['locked'] and
                    all(not d['ok'] and d['stage']=='engine.ptx' for d in check['devices']),'Missing PTX diagnostic')
            report['checks']['missing-module'].update(check)
        finally:missing.rename(src)
    flag='--inspect' if a.host_only else '--prepare'
    examples=root/'examples'
    scene=freeze('mirrors',examples,'office.rad','two_mirrors.rad')
    for d in (0,1,2,3):
        info=metadata('mirror-'+str(d),'rtrace','--inspect','-dr',str(d),scene)
        require(info['mirror_paths']==2*d,'bad mirror chain assembly')
    table=scene.read_bytes()
    require(b'polygon\0cone\0' in table,'Missing RGB primitive type table')
    optional=temp/'optional.oct'
    optional.write_bytes(table.replace(b'polygon\0cone\0',b'polygon\0unused_future\0',1))
    accepted=metadata('unused-type','rtrace','--inspect',optional)
    require(accepted['triangles']>0 and 'messages' not in report['checks']['unused-type'],'Unused type handling')
    bad=temp/'other-format.oct'
    bad.write_bytes(table.replace(b'polygon\0cone\0',b'new_shape\0cone\0',1))
    command('unknown-shape','rtrace',['--inspect',bad],expect=False)
    require('new_shape' in report['checks']['unknown-shape']['messages'],'Missing type name in error')
    bad.write_bytes(table[:-1])
    command('incomplete-table','rtrace',['--inspect',bad],expect=False)
    command('bad-field','rtrace',['--inspect','-o?',scene],expect=False)
    command('bad-dr','rtrace',['--inspect','-dr','-1',scene],expect=False)
    command('bad-device-arg','accelerad_gpu',['--device','x'],expect=False)
    for value in ("0","32","x"):
        command("trace-depth-"+value,"rtrace",["--inspect","--trace-depth",value,scene],expect=False)
    command('invalid-mode','rpict',['--inspect','-g-',scene],expect=False)
    for name in ('test.amb','silent.hdr','depth.z','error.log','matrix.mtx'):
        require(not (temp/name).exists(),name)
    metadata('event-fields','rtrace',flag,'-ovTosvW','-aa','0',scene)
    metadata('image','rpict',flag,'-ab','2','-ps','4','-aa','.1','-af','test.amb',
             '-o','silent.hdr','-z','depth.z','-e','error.log','-vta','-vh','180','-vv','180',scene)
    flux=metadata('flux-pass','rfluxmtx',flag,'-',examples/'sky.rad',examples/'office.rad')
    require(flux['bins']==145,'sky bins')
    flux=metadata('flux-sender','rfluxmtx',flag,examples/'sender.rad',examples/'receiver.rad',examples/'office.rad')
    require(flux['bins']==1,'sender bins')
    model=freeze('patterned',examples,'instance_texture.rad')
    (temp/'copies.rad').write_text("void instance a\n1 patterned.oct\n0\n0\n"
        "void instance b\n9 patterned.oct -s 2 -rz 90 -t 6 0 0\n0\n0\n",encoding='ascii')
    copies=freeze('copies',temp,'copies.rad')
    info=metadata('placed-patterns','rtrace',flag,copies)
    require(info['instances']==2 and info['patterns']>=8 and info['triangles']==4,'per-instance descriptors')
    curves=freeze('curved',examples,'curved_lights.rad')
    args=[flag,'-dr','1','-ab','2','-aa','0']
    if not a.host_only:args.append('--validate-api')
    info=metadata('analytic-only','rtrace',*args,curves)
    require(info['analytic']==9 and info['analytic_lights']==7 and info['triangles']==0
            and info['mirror_paths']==1 and not info['skipped'],'analytical shapes')
    (temp/'placed.rad').write_text('void instance curved_reflection\n10 curved.oct -mx -s 1.75 -rz 20 -t 2.5 1 0\n0\n0\n'
            'void plastic p\n0\n0\n5 .25 .25 .25 0 0\np polygon a\n0\n0\n9 -1 -1 -1  1 -1 -1  0 1 -1\n',encoding='ascii')
    mixed=freeze('mixed',temp,'placed.rad')
    info=metadata('analytic-mixed','rpict',*args,mixed)
    require(info['analytic']==9 and info['analytic_lights']==7 and info['triangles']==1
            and info['instances']==1 and not info['skipped'],'mixed geometry acceleration')
    info=metadata('analytic-coefficients','rcontrib',flag,'-m','warm',mixed)
    require(info['analytic_lights']==7 and info['bins']==1,'light modifier binding')
    scene=freeze('sky',examples,'office.rad','sky.rad')
    request=['-I+','-e','MF=1','-f','reinhart.cal','-b','rbin','-bn','Nrbins','-o','matrix.mtx','-m','sky_glow']
    info=metadata('daylight-coefficients','rcontrib',flag,*request,scene)
    require(info['bins']==146,'reinhart bins')
    for name in ('test.amb','silent.hdr','depth.z','error.log','matrix.mtx'):
        require(not (temp/name).exists(),f'{name} written in preparation mode')
    if a.upstream:
        folder=a.upstream.resolve()
        paths=sorted(folder.glob('*.rif'))
        require(paths,'missing upstream RIF scenes')
        for path in paths:
            data=inspect(folder,programs,read_rif(path),temp/'upstream.oct',flag)
            print(path.stem,data['stage'],data.get('triangles',''),flush=True)
            require(not data['stage'].endswith('error'),str(data))
            require(data['locked'] and not data['ray_launches'] and not data['analysis_launches'],path.name)
            report['upstream'][path.stem]=data
    entries=[x for x in (*report['checks'].values(),*report['upstream'].values()) if 'ray_launches' in x]
    report.update(renderer_launches=sum(x['ray_launches'] for x in entries),
                  analysis_launches=sum(x['analysis_launches'] for x in entries),guarded_checks=len(entries))
    require(all(x['locked'] for x in entries) and report['renderer_launches']==0 and report['analysis_launches']==0,'GPU lock')
    return report
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--root',type=Path,default=BASE/'release/AcceleradNext')
    p.add_argument('--host-only',action='store_true')
    p.add_argument('--upstream',nargs='?',const=RENDERS,type=Path,help='Optional folder of trusted .rif test scenes')
    p.add_argument('--output',type=Path,default=BASE/'out/structure.json')
    a=p.parse_args()
    (BASE/'out').mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="portable test-",dir=BASE/'out') as tmp:
        temp=Path(tmp).resolve()
        if a.root.suffix.lower()=='.zip':
            from archive_io import unpack
            root=unpack(a.root,temp)
        else:
            root=temp/'AcceleradNext'
            shutil.copytree(a.root,root,ignore=shutil.ignore_patterns('cache','diagnostics','results'))
        report=run(root,temp,a)
    a.output.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
    print(len(report['checks']),'checks,',len(report['upstream']),'RIF inputs. No rays launched.')
if __name__=='__main__':main()
