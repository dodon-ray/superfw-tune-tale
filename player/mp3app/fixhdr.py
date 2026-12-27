import sys
p=sys.argv[1]
d=bytearray(open(p,'rb').read())
d=d[:0xBD]+bytes([(-(0x19+sum(d[0xA0:0xBD])))&0xFF])+d[0xBE:]
open(p,'wb').write(d)
