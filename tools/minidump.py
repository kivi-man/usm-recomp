# Write a small minidump (thread stacks) of a running process: python -I minidump.py <pid> <out.dmp>
import ctypes,sys
from ctypes import wintypes
pid=int(sys.argv[1]); out=sys.argv[2]
k32=ctypes.WinDLL('kernel32',use_last_error=True); dbg=ctypes.WinDLL('dbghelp',use_last_error=True)
h=k32.OpenProcess(0x0400|0x0010,False,pid)  # QUERY_INFORMATION | VM_READ
if not h: sys.exit('OpenProcess failed %d'%ctypes.get_last_error())
k32.CreateFileW.restype=wintypes.HANDLE
f=k32.CreateFileW(out,0x40000000,0,None,2,0x80,None)
ok=dbg.MiniDumpWriteDump(wintypes.HANDLE(h),pid,wintypes.HANDLE(f),0,None,None,None)
k32.CloseHandle(wintypes.HANDLE(f)); k32.CloseHandle(wintypes.HANDLE(h))
print('ok' if ok else 'failed %d'%ctypes.get_last_error())
