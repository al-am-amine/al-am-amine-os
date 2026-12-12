import struct,zlib,sys
d=open(sys.argv[1],"rb").read(); w,h=480,800
rows=bytearray()
for y in range(h):
    rows+=b"\0"; rows+=bytes(b for x in range(w) for b in d[(y*w+x)*4:(y*w+x)*4+3])
def ch(t,b): return struct.pack(">I",len(b))+t+b+struct.pack(">I",zlib.crc32(t+b))
open(sys.argv[2],"wb").write(b"\x89PNG\r\n\x1a\n"+ch(b"IHDR",struct.pack(">IIBBBBB",w,h,8,2,0,0,0))+ch(b"IDAT",zlib.compress(bytes(rows)))+ch(b"IEND",b""))
