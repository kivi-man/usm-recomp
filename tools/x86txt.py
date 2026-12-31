"""Prints a generated function as plain x86: python tools/x86txt.py generated/retail 0010FF90 [more...]"""
import sys,glob,re
want=set(a.upper() for a in sys.argv[2:])
for f in glob.glob(sys.argv[1]+'/*.cpp')+glob.glob(sys.argv[1]+'/src/**/*.cpp',recursive=True):
    s=open(f,encoding='utf8',errors='replace').read()
    for a in list(want):
        i=s.find('X86_FUNC(__imp__sub_%s)'%a)
        if i<0: continue
        want.discard(a); print('==',a,f)
        for l in s[i:s.index('\n}',i)].split('\n'):
            m=re.match(r'\s*// (.*)|(loc_\w+:)',l)
            if m: print(m[1] or m[2])
