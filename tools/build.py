"""Compile the standalone Windows back end with MSVC and NVRTC. No nvcc or CUDA import library."""
from pathlib import Path
import argparse
import ctypes as C
import os
import subprocess
import tempfile
import glob
import shutil
import sys
import re

BASE = Path(__file__).resolve().parents[1]
SRC = BASE / "rtx"
OUT = BASE / "out" / "bin"
LOCAL = BASE / "external"

def locate(key, choices, sentinel):
    paths = [os.environ[key]] if key in os.environ else choices
    for folder in paths:
        if (Path(folder) / sentinel).is_file():
            return Path(folder).resolve()
    raise FileNotFoundError(f"Set {key} to the directory containing {sentinel}")

def dirs():
    cuda = Path(os.environ.get("CUDA_PATH", "C:/Program Files/NVIDIA GPU Computing Toolkit/CUDA/v12.9"))
    installed = sorted(glob.glob("C:/ProgramData/NVIDIA Corporation/OptiX SDK 9*/include"),
                       reverse=True)
    sdk = locate("OPTIX_INCLUDE", [LOCAL / "optix-dev-main/include",
                 *(x for x in installed if "9.1" in x), *installed], "optix.h")
    version = re.search(r"^\s*#\s*define\s+OPTIX_VERSION\s+(\d+)",
                        (sdk / "optix.h").read_text("utf-8"), re.MULTILINE)
    if not version or version[1] != '90100':
        raise ValueError("This preview requires OptiX 9.1 headers. Set OPTIX_INCLUDE to the 9.1 include directory.")
    hdr = locate("CUDA_INCLUDE", [LOCAL / "cuda_headers/nvidia/cuda_runtime/include", cuda / 'include'], "cuda.h")
    return sdk,hdr,cuda

def nvrtc(cuda):
    for lib in [os.environ.get("NVRTC_BIN"),LOCAL / "nvrtc_package/nvidia/cuda_nvrtc/bin",cuda/"bin"]:
        if not lib or not Path(lib).exists():
            continue
        lib = Path(lib).resolve()
        hits = list(lib.glob("nvrtc64_*.dll"))
        if not hits:
            continue
        keep = os.add_dll_directory(str(lib))
        for builtins in lib.glob("nvrtc-builtins64_*.dll"):
            C.WinDLL(str(builtins))
        return C.WinDLL(str(sorted(hits,key=lambda s:len(s.name))[0])), keep
    raise FileNotFoundError("Set NVRTC_BIN to the NVIDIA NVRTC bin directory.")

def compile_ptx(filename, arch, name=None, define=None):
    sdk,hdr,cuda = dirs()
    lib,keep = nvrtc(cuda)
    def fn(name, *types):
        f = getattr(lib, 'nvrtc'+name)
        f.argtypes = types
        f.restype = C.c_int
        return f
    prog = C.c_void_p()
    p,cp,int_,sz = C.c_void_p,C.c_char_p,C.c_int,C.c_size_t
    def check(status):
        if status:
            raise RuntimeError(f"NVRTC error {status} compiling {filename}")
    raw = (SRC/filename).read_bytes()
    check(fn("CreateProgram",C.POINTER(p),cp,cp,int_,p,p)(C.byref(prog),raw,filename.encode(),0,None,None))
    try:
        opts = ["--std=c++17","--gpu-architecture=compute_"+str(arch), "--device-as-default-execution-space"]
        opts += ["-I"+str(path) for path in (SRC,sdk,hdr)]
        if filename=="engine.cu":opts.append("--relocatable-device-code=true")
        if define:opts.extend(["-D"+define,"--diag-suppress=177"])
        args = (cp*len(opts))(*(s.encode("mbcs") for s in opts))
        status = fn("CompileProgram",p,int_,C.POINTER(cp))(prog,len(opts),args)
        def get(key):
            size=sz()
            check(fn("Get"+key+"Size",p,C.POINTER(sz))(prog,C.byref(size)))
            buffer=C.create_string_buffer(size.value)
            check(fn("Get"+key,p,p)(prog,buffer))
            return buffer.value
        log=get("ProgramLog")
        if log:
            print(log.decode(errors='replace'),file=sys.stderr)
        check(status)
        ptx=get("PTX")
        target=name or Path(filename).with_suffix('.ptx')
        with tempfile.NamedTemporaryFile(dir=OUT,delete=False,suffix='.ptx.tmp') as fp:
            fp.write(ptx)
        Path(fp.name).replace(OUT/target)
        print(target,len(ptx),"PTX bytes")
    finally:
        fn("DestroyProgram",C.POINTER(p))(C.byref(prog))
        keep.close()

def toolchain():
    sdk,hdr,_ = dirs()
    options = [Path(x) for x in (os.environ.get("VCVARS64"),) if x]
    options += [Path(x) for old in (' (x86)','') for x in glob.glob('C:/Program Files'+old+'/Microsoft Visual Studio/*/*/VC/Auxiliary/Build/vcvars64.bat')]
    if not options:
        raise RuntimeError("Install MSVC x64 Build Tools or set VCVARS64.")
    with tempfile.TemporaryDirectory(dir=BASE) as td:
        # Run the MSVC environment setup once. All build products stay under BASE.
        helper = Path(td)/"compiler.cmd"
        helper.write_text(f'@echo off\ncall "{options[0]}" >nul\nif errorlevel 1 exit /b 1\nset\n',encoding="mbcs")
        env = subprocess.run(['cmd.exe','/d','/c',helper.name],
                             cwd=td,check=True,stdout=subprocess.PIPE).stdout.decode('mbcs',errors='replace')
        newenv = dict(line.split('=',1) for line in env.splitlines() if '=' in line and not line.startswith('='))
        # Keep tool discovery local to the compiler, SDK and Windows. In particular
        # never resolve a Radiance program via the user's workstation PATH.
        k=next(k for k in newenv if k.upper()=='PATH')
        path=newenv[k].split(';')
        newenv[k]=';'.join(v for v in path if v and any(w in v.lower() for w in
            ('microsoft visual studio','windows kits',r'\windows\system32')) and Path(v).is_dir())
        newenv[k]+=';'+os.environ['SystemRoot']+r'\System32;'+os.environ['SystemRoot']
        return newenv,options[0].parents[3]/'Common7/IDE/CommonExtensions/Microsoft/CMake'

def host(args):
    """Build directly with cl and link. Read the CMake component lists once."""
    import concurrent.futures, hashlib
    sdk,hdr,_ = dirs()
    env,_=toolchain()
    search=next(v for k,v in env.items() if k.upper()=='PATH')
    def tool(filename):
        return next(str(Path(d)/(filename+'.exe')) for d in search.split(';') if (Path(d)/(filename+'.exe')).is_file())
    cc,link,lib=map(tool,['cl','link','lib'])
    def execute(cmd):
        run=subprocess.run(cmd,env=env,cwd=BASE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        try: log=run.stdout.decode('utf-8')
        except UnicodeError:log=run.stdout.decode('mbcs',errors='replace')
        if log.strip(): print(log.strip(),flush=True)
        if run.returncode: raise RuntimeError('Failed: '+subprocess.list2cmdline(list(map(str,cmd))))
    cm=(BASE/'CMakeLists.txt').read_text('utf-8')
    components={}
    cm=re.sub(r'foreach\(t ([^)]+)\)\s+component\((.*?)\)\s+endforeach\(\)',
              lambda m:'\n'.join('component('+m.group(2).replace('$'+'{t}',n)+')' for n in m.group(1).split()),cm)
    for line in re.findall(r'\bcomponent\(([^)]+)\)',cm):
        name,folder,*files=line.split()
        components[name]=[Path(os.path.normpath(Path('src')/folder/f)) for f in files]
    for name,files in re.findall(r'target_sources\((\w+)\s+PRIVATE\s+([^)]+)\)',cm):
        components[name].extend(map(Path,files.split()))
    libs=['rtrad','radiance','raycalls']
    if 'next_gpu' in components: libs.append('next_gpu')
    unknown=set(args.target)-components.keys()
    if unknown: raise ValueError(str(unknown))
    targets=[n for n in components if n in libs or not args.target or n in args.target]
    obj=Path('out/obj')
    obj.mkdir(exist_ok=True)
    def legacy(name):
        return name.startswith('accelerad_') and name not in ('accelerad_gpu','accelerad_rfluxmtx')
    # Absolute names can contain non-ASCII characters. Use wide CreateProcess
    # via subprocess. No build step invokes Radiance or a shell command from input.
    common=['/nologo','/c','/MT','/O2','/utf-8','/W2','/wd4819','/wd4828',
            '/D_CRT_SECURE_NO_DEPRECATE','/D_CRT_NONSTDC_NO_DEPRECATE','/DEZXML_NOMMAP','/DWIN32',
            '/Isrc/common','/Isrc/rt','/Irtx','/I'+str(sdk),'/I'+str(hdr)]
    cmds={}
    inputs={}
    for name in targets:
        inputs[name]=[]
        for file in components[name]:
            dst=obj/('_'.join(file.parts)+'.obj')
            inputs[name].append(dst)
            flags=['/std:c++17','/EHsc'] if file.suffix=='.cpp' else ['/std:c11','/Dfseeko=fseek','/Dstrcasecmp=_stricmp']
            cmds[dst]=(file,[cc,*common,*flags,'/Fo'+str(dst),str(file)])
    # Conservative invalidation when a header or a build option changes.
    def stamp(files):
        return max((p.stat().st_mtime_ns for p in files),default=0)
    general=stamp([*Path('src').rglob('*.h'),sdk/'optix.h',hdr/'cuda.h'])
    gpu=stamp([*SRC.rglob('*.h'),*SRC.rglob('*.hpp')])
    def stale(dst,sources):
        return not dst.exists() or stamp(sources)>stamp([dst])
    failures=[]
    def job(item):
        dst,(file,cmd)=item
        ts=stamp([dst]) if dst.is_file() else 0
        sig=dst.with_suffix('.key')
        key=hashlib.sha256(repr(cmd).encode()).hexdigest()
        if max(general, gpu, stamp([file])) > ts or not sig.exists() or sig.read_text() != key:
            execute(cmd)
            sig.write_text(key)
    def parallel(func,entries):
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            tasks=[pool.submit(func,k) for k in entries]
            for task in tasks:
                try: task.result()
                except Exception as ex: failures.append(str(ex))
    parallel(job,cmds.items())
    def archive(name):
        dst=obj/(name+'.lib')
        if stale(dst,[*inputs[name],Path('CMakeLists.txt')]):execute([lib,'/nologo','/out:'+str(dst),*inputs[name]])
    if not failures: parallel(archive,libs)
    def assemble(name):
        files=inputs[name].copy()
        if name in ('accelerad_rtrace','pmapdump'): files.append(obj/'raycalls.lib')
        if legacy(name) or name in ("mkpmap","pmapdump"): files.append(obj/'radiance.lib')
        if name.startswith('accelerad_') and 'next_gpu' in libs: files.append(obj/'next_gpu.lib')
        files.append(obj/'rtrad.lib')
        dst=OUT/(name+'.exe')
        options=[]
        if name=='AcceleradRT':options=['/subsystem:windows','user32.lib','gdi32.lib','comdlg32.lib','shell32.lib','comctl32.lib']
        if stale(dst,[*files,Path('CMakeLists.txt'),Path('tools/build.py')]):
            execute([link,*options,'/nologo','/opt:ref','/opt:icf','/manifest:embed','/incremental:no','/out:'+str(dst),*files,'ws2_32.lib','advapi32.lib'])
        print('OK '+dst.name)
    if not failures:parallel(assemble,[k for k in targets if k not in libs])
    if failures:
        for msg in failures[:5]:print(msg)
        raise SystemExit(f'{len(failures)} build errors')
    for pat in ('*.cal','*.fnt','*.xml'):
        (BASE/'out/lib').mkdir(exist_ok=True)
        for file in (BASE/'src').rglob(pat):shutil.copy2(file,BASE/'out/lib')
    if args.install:
        dest=BASE/'release'/'AcceleradNext'
        for d in ('bin','lib'): (dest/d).mkdir(parents=True,exist_ok=True)
        if args.host_only:
            gpu_files = [*SRC.rglob('*.cu'), *SRC.rglob('*.cuh'), SRC/'nx_model.h']
            if any(stale(OUT/file,gpu_files) for file in ('engine.ptx','ambient.ptx')):
                raise RuntimeError('Missing or outdated PTX. Run tools/build.py --install without --host-only.')
        for n in components.keys()-set(libs):
            shutil.copy2(OUT/(n+'.exe'),dest/'bin')
        for file in ('engine.ptx','ambient.ptx'):shutil.copy2(OUT/file,dest/'bin')
        for pat in ('*.cal','*.fnt','*.xml'):
            for file in (BASE/'src').rglob(pat):shutil.copy2(file,dest/'lib')
        shutil.copy2(BASE/'License.txt',dest)
        shutil.copy2(BASE/'LICENSE',dest)
        for name in ('notices','examples','docs'):
            shutil.copytree(BASE/name,dest/name,dirs_exist_ok=True,
                            ignore=shutil.ignore_patterns('*.hdr','*.oct','*.octf','*.bmp','*.log','__pycache__'))
        for n in ('README.md','README_zh.md','Start.cmd','Check-GPU.cmd','Render-Example.cmd'):
            if (BASE/n).is_file():shutil.copy2(BASE/n,dest/n)

if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('--arch',type=int,default=75)
    p.add_argument('--jobs',type=int,default=6)
    p.add_argument('--host-only',action='store_true')
    p.add_argument('--ptx-only',action='store_true')
    p.add_argument('--install',action='store_true')
    p.add_argument('target',nargs='*')
    args=p.parse_args()
    if args.host_only and args.ptx_only:
        p.error("Choose only one of --host-only and --ptx-only")
    if args.install and (args.ptx_only or args.target):
        p.error("--install requires a complete host build")
    if args.jobs < 1:
        p.error("--jobs must be positive")
    os.chdir(BASE)
    OUT.mkdir(exist_ok=True,parents=True)
    if not args.host_only:
        compile_ptx('engine.cu',args.arch)
        compile_ptx('ambient.cu',args.arch)
    if not args.ptx_only:
        host(args)
