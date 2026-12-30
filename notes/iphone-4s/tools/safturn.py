"""safturn.py DEVICE APP UNLOCKSLIDE SAFARI [SECONDS=60]: real boot, unlock, open Safari, turn it; counts what the accelerometer is asked."""
import json,os,re,subprocess,sys,collections
work=os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)),"..","..","..","EXTERNAL","build","a5-work")); device,app,slide,safari=sys.argv[1:5]; at=float(sys.argv[5]) if len(sys.argv)>5 else 60
i=device.ljust(32,"0"); s=lambda t,**c:["--send",str(t),json.dumps(c)]; shot=lambda t,n:["--shot",str(t),os.path.join(work,"shots","saf-%s-%s.png"%(device,n))]
a=[os.path.join(work,app,"iOS-Emulator.exe"),"--run",i,"--seconds",str(at+32),*s(at,cmd="button",button=0,down=True),*s(at+.2,cmd="button",button=0,down=False),"--swipe","%s,%s,0.6"%(slide,at+3),"--swipe","%s,%s,0.6"%(slide,at+7),*shot(at+12,"a"),
   "--swipe","%s,%s,%s,0.1"%(safari,safari,at+13),*s(at+17,cmd="motion",x=0,y=9.8,z=0),*shot(at+20,"b"),*s(at+21,cmd="motion",x=9.8,y=0,z=0),*shot(at+28,"c")]
r=subprocess.run(a,env=dict(os.environ,IOS_EMULATOR_DATA=os.path.join(work,"data"),IOS_EMULATOR_ENGINE_ARGS=os.environ.get("EXTRA","")+" -msg timestamp=on -trace enable=lis302dl_log -trace enable=lis302dl_poll_log"),capture_output=True,text=True,errors="replace",timeout=200)
log=open(os.path.join(work,"data","logs","worker-%s.log"%i[:8]),errors="replace").read()
print(device,r.returncode,r.stdout[-120:]); print(re.findall(r".*OUT_X polls.*",log)[-3:]); print(collections.Counter(re.findall(r"(read reg 0x\w+|write 0x\w+ to reg 0x\w+)",log)).most_common(16))
print("\n".join(l[11:22]+l[l.find("lis302dl_log")+12:].strip()[:90] for l in log.splitlines() if "lis302dl_send" in l or "reg 0x31" in l)[:4500])
subprocess.run([sys.executable,os.path.join(work,"..","..","..","notes","iphone-4s","tools","montage.py"),os.path.join(work,"shots","saf-%s.png"%device),*[os.path.join(work,"shots","saf-%s-%s.png"%(device,n)) for n in "abc"]])