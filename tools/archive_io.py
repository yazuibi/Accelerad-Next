"""Portable and source archive integrity for our own local builds."""
from hashlib import sha256
from pathlib import Path
import re, zipfile

def version(base):
    return re.search(r'#define NX_VERSION "([0-9.a-z-]+)"',(base/'rtx/nx_model.h').read_text('utf-8'))[1]

def digest(f):
    return sha256(f.read_bytes()).hexdigest()

def validate(z,prefix):
    header=prefix+'/'
    names=z.namelist()
    seen=set()
    if not names or len(names)>10000 or sum(i.file_size for i in z.infolist())>1<<30:
        raise ValueError('Unexpected archive dimensions')
    for name in names:
        if not name.startswith(header) or name.casefold() in seen:
            raise ValueError('Unexpected or duplicate member '+name)
        parts=name.split('/')
        if any(not p or p in ('.','..') or p.endswith((' ','.')) or any(c in p for c in '\\:\r\n\0')
               or Path(p).is_reserved() for p in parts):
            raise ValueError('Bad file name '+name)
        seen.add(name.casefold())
    manifest=header+'SHA256SUMS'
    members=set(names)-{manifest}
    for line in z.read(manifest).decode('utf-8').splitlines():
        mark,key=line.split('  ',1)
        name=header+key
        if name not in members or mark!=sha256(z.read(name)).hexdigest():
            raise ValueError('Invalid package entry '+key)
        members.remove(name)
    if members:
        raise ValueError('Unlisted package entries: '+repr(members))
    return len(names)

def unpack(f,base,prefix='AcceleradNext'):
    out=base/prefix
    if out.exists():raise FileExistsError(out)
    side=f.with_suffix('.zip.sha256')
    if side.is_file() and side.read_text('ascii').split()[0]!=digest(f):
        raise ValueError('Package digest differs')
    with zipfile.ZipFile(f) as z:
        validate(z,prefix)
        z.extractall(base)
    return out

def write(dest,files,prefix,staged=None):
    hashes={name:digest(path) for name,path in sorted(files.items())}
    data=''.join(f'{hash_}  {key}\n' for key,hash_ in hashes.items()).encode('utf-8')
    if staged is not None:(staged/'SHA256SUMS').write_bytes(data)
    dest.parent.mkdir(exist_ok=True,parents=True)
    temp=dest.with_suffix('.zip.partial')
    with zipfile.ZipFile(temp,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for key in hashes:
            z.write(files[key],prefix+'/'+key)
        z.writestr(prefix+'/SHA256SUMS',data)
    with zipfile.ZipFile(temp) as z:
        n=validate(z,prefix)
    temp.replace(dest)
    mark=digest(dest)
    dest.with_suffix('.zip.sha256').write_bytes(f'{mark}  {dest.name}\n'.encode())
    print(f'{dest.name} {n} files verified, {dest.stat().st_size/1048576:.2f} MiB\n{mark}')
