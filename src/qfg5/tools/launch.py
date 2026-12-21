# start QfG5.exe without activating (SW_SHOWNOACTIVATE); prints pid
import subprocess,sys,os
si=subprocess.STARTUPINFO();si.dwFlags=1;si.wShowWindow=4
p=subprocess.Popen([os.path.abspath('QfG5.exe')]+sys.argv[1:],cwd=os.getcwd(),startupinfo=si)
print(p.pid)
