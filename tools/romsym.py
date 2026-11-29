"""Read data at a symbol/vram in a section.  python3 -I romsym.py SECTION VRAM COUNT [w|h|b]"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from paths import ROM, SYMS, DATASYMS
import re,struct,sys
rom=open(ROM,'rb').read()
secs={}
for path in (DATASYMS,SYMS):
    for s in open(path).read().split('[[section]]')[1:]:
        n=re.search(r'name = "([^"]*)"',s).group(1); r=re.search(r'rom = (\S+)',s)
        if not r: continue
        secs.setdefault(n,[]).append((int(r.group(1),0),int(re.search(r'vram = (\S+)',s).group(1),0),int(re.search(r'size = (\S+)',s).group(1),0)))
def read(sec,va,n,k='w'):
    for r,v,z in secs[sec]:
        if v<=va<v+z or (z and v<=va<v+z+0x100000):
            off=r+va-v; w={'w':4,'h':2,'b':1}[k]; f={'w':'>I','h':'>H','b':'>B'}[k]
            return [struct.unpack(f,rom[off+i*w:off+i*w+w])[0] for i in range(n)]
if __name__=='__main__':
    sec,va,n=sys.argv[1],int(sys.argv[2],0),int(sys.argv[3]); k=sys.argv[4] if len(sys.argv)>4 else 'w'
    print(' '.join(hex(x) for x in read(sec,va,n,k)))
