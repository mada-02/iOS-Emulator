"""web.py DEVICE APP BOOTSECONDS [URL]: real boot with the internet on, unlock, a web page in Safari; the SDIO trace goes to log/web-DEVICE.log"""
import json,os,re,shutil,subprocess,sys,collections
work=os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)),"..","..","..","EXTERNAL","build","a5-work")); device,app,at=sys.argv[1],sys.argv[2],float(sys.argv[3]); url=sys.argv[4] if len(sys.argv)>4 else "http://example.com/"
i=device.ljust(32,"0"); lock=open(os.path.join(work,"data","library","records",i,"base","device.lock.json")).read(); major=int(re.search(r'"version"\s*:\s*"(\d+)\.',lock).group(1))
icon={6:(120,958),7:(471,958)}.get(major,(297,958)); P=lambda x,y:(y/1024,1-x/768)
sw=lambda a,b,t,d:["--swipe","%.4f,%.4f,%.4f,%.4f,%s,%s"%(*P(*a),*P(*b),t,d)]; hold=lambda p,t:sw(p,p,t,0.1); s=lambda t,**c:["--send",str(t),json.dumps(c)]
slide=((290,960),(540,960)) if major<7 else ((60,930),(700,930)); shot=lambda t,n:["--shot",str(t),os.path.join(work,"shots","web-%s-%s.png"%(device,n))]
a=[os.path.join(work,app,"iOS-Emulator.exe"),"--run",i,"--internet","--seconds",str(at+75),*s(at,cmd="button",button=0,down=True),*s(at+.2,cmd="button",button=0,down=False),*sw(*slide,at+3,.6),*sw(*slide,at+7,.6),*hold(icon,at+16),*hold((300,42),at+22),*s(at+25,cmd="type",text=url),*hold((442,990),at+27.5),*hold((710,861),at+29.5),*shot(at+45,"a"),*shot(at+72,"b")]
r=subprocess.run(a,env=dict(os.environ,IOS_EMULATOR_DATA=os.path.join(work,"data"),IOS_EMULATOR_ENGINE_ARGS="-trace enable=ipod_touch_sdio_log -msg timestamp=on"),capture_output=True,text=True,errors="replace",timeout=300)
src=os.path.join(work,"data","logs","worker-%s.log"%i[:8]); dst=os.path.join(work,"log","web-%s.log"%device); shutil.copy(src,dst); log=open(dst,errors="replace").read()
print(device,r.returncode,len(log)); print("\n".join(re.findall(r".*Web proxy.*",log)[-6:])); print("iovars:",collections.Counter(re.findall(r"iovar[^\n]{0,60}",log)).most_common(3))
subprocess.run([sys.executable,os.path.join(work,"..","..","..","notes","iphone-4s","tools","montage.py"),os.path.join(work,"shots","web-%s.png"%device),*[os.path.join(work,"shots","web-%s-%s.png"%(device,n)) for n in "ab"]])