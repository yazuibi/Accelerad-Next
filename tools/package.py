"""Create a portable, cache-free archive from the staged Windows executables."""
from pathlib import Path
from archive_io import version,write
import argparse
BASE=Path(__file__).resolve().parents[1]
def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--root',type=Path,default=BASE/'release/AcceleradNext')
    parser.add_argument('--source',action='store_true',help='Package the independent source tree instead of the portable build.')
    a=parser.parse_args()
    root=a.root.resolve()
    tag=version(BASE)
    if a.source:
        allowed={'.h','.c','.cpp','.cu','.cuh','.hpp','.cal','.xml','.fnt','.py','.md','.rad','.rif','.txt','.png'}
        files={n:BASE/n for n in ('LICENSE','.gitignore','.gitattributes','README.md','Render-Example.cmd','README_zh.md','CMakeLists.txt','Start.cmd','Check-GPU.cmd','License.txt')}
        for directory in ('docs','rtx','src','tools','examples','notices'):
            for f in (BASE/directory).rglob('*'):
                if (not f.is_file() or f.is_symlink() or f.suffix.lower() not in allowed
                        or any(p.startswith('.') or p=='__pycache__' for p in f.relative_to(BASE).parts)):continue
                files[f.relative_to(BASE).as_posix()]=f
        write(root.parent/f'AcceleradNext-{tag}-source.zip',files,'AcceleradNext-src')
        return
    dest=root.parent/f'AcceleradNext-{tag}-win64.zip'
    required=('LICENSE','README.md','docs/PROVENANCE.md','Render-Example.cmd','examples/studio.rif','examples/studio.rad','README_zh.md','Check-GPU.cmd','Start.cmd','License.txt','bin/engine.ptx','bin/ambient.ptx','examples/office.rif',
              'notices/Accelerad.txt','notices/OptiX-stubs.txt','notices/ezxml.txt','notices/tiff.txt','notices/kmeans.txt','notices/Hilbert.txt','notices/gendaymtx.txt','notices/dcglare.txt','docs/studio.png',
              'bin/AcceleradRT.exe','bin/accelerad_gpu.exe','bin/accelerad_rpict.exe','bin/accelerad_rtrace.exe',
              'bin/accelerad_rcontrib.exe','bin/accelerad_rfluxmtx.exe','bin/oconv.exe','lib/rayinit.cal')
    patterns=('LICENSE','*.md','*.cmd','*.txt','bin/*.exe','bin/*.ptx','lib/*.cal','lib/*.fnt','lib/*.xml','examples/*.rad','examples/*.rif','notices/*.txt','docs/*.md','docs/*.png')
    files={f.relative_to(root).as_posix():f for pat in patterns for f in root.glob(pat)
           if f.is_file() and not f.is_symlink()}
    if set(required)-files.keys():raise RuntimeError(f'Missing {set(required)-files.keys()}')
    for name in files:
        if name.startswith(('bin/', 'lib/')):continue
        other=BASE/name
        if not other.is_file() or files[name].read_bytes()!=other.read_bytes():
            raise RuntimeError(f"Untracked or stale file {name}. Refresh the staged install first")
    write(dest,files,'AcceleradNext',root)
if __name__=='__main__':main()
