# print the exe's load base from a minidump, and the module-relative address of a host crash address
import struct,sys
d=open(sys.argv[1],'rb').read(); addr=int(sys.argv[2],16)
n,dirr=struct.unpack_from('<II',d,8)
for i in range(n):
    t,size,rva=struct.unpack_from('<III',d,dirr+i*12)
    if t==4:
        cnt=struct.unpack_from('<I',d,rva)[0]
        for j in range(cnt):
            o=rva+4+j*108; base,sz=struct.unpack_from('<QI',d,o); nrva=struct.unpack_from('<I',d,o+20)[0]
            ln=struct.unpack_from('<I',d,nrva)[0]; name=d[nrva+4:nrva+4+ln].decode('utf-16le')
            if base<=addr<base+sz: print(name,hex(base),'rva',hex(addr-base))
