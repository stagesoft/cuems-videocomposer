# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
"""Critical cases of the compositor, driven for LINE COVERAGE. Root on the bench.

Ported from the A1 case runner of the 2026-12-19 critical-test run. Changes: work folder, outputs and project name
come from the environment; C18 has a lock-file variant; C03 (virtual machine) and C22 (reinstalls the package) are
left out. Case results printed here come from an instrumented build and are NOT critical-test results.
Imported by run_e2e.py, which owns the service drop-in, the restarts and the restore.
"""
import glob,json,os,re,signal,subprocess as sp,sys,threading,time
B=os.environ.get("COV_WORK","/var/lib/cuems-coverage"); M=B+"/media/"; SN=B+"/snap"; DC="/etc/cuems/display.conf"
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); import osc
C=osc.Compositor(); send=C.send; U="cuems-videocomposer"
def connected():
    return [os.path.basename(os.path.dirname(p)).split("-",1)[1] for p in sorted(glob.glob("/sys/class/drm/card*-*/status")) if open(p).read().strip()=="connected"]
O1,O2=(os.environ.get("COV_OUTPUTS","").split(",") if os.environ.get("COV_OUTPUTS") else (connected()+["HDMI-A-1","HDMI-A-2"])[:2])
def sh(c): return sp.run(c,shell=True,capture_output=True,text=True).stdout.strip()
def pid(): return int(sh(f"systemctl show -p MainPID --value {U}") or 0)
def rss(): return int(re.search(r"VmRSS:\s+(\d+)",open(f"/proc/{pid()}/status").read()).group(1))
def jr(since,extra=""): return sh(f"journalctl -t Cuems:videocomposer --since @{since:.3f} -o cat {extra}").splitlines()
def conf(region2=1920,x1="",x2=""):
    off="".join(f"[output:{c}]\nenabled=false\n\n" for c in (os.path.basename(os.path.dirname(p)).split("-",1)[1] for p in sorted(glob.glob("/sys/class/drm/card*-*/status"))) if c not in (O1,O2))
    return (f"canvas_layout=custom\n\n{off}[output:{O1}]\nresolution=1920x1080\nrefresh=60\ncanvas_region=0,0,1920,1080\n{x1}\n"
            f"[output:{O2}]\nresolution=1920x1080\nrefresh=60\ncanvas_region={region2},0,1920,1080\n{x2}")
def wait_up(t0,limit=60):
    while time.time()-t0<limit:
        if pid() and any("Entering video update loop" in l for l in jr(t0)): time.sleep(1); return time.time()-t0
        time.sleep(.3)
    raise RuntimeError("compositor not up")
def restart(text=None):
    if text: open(DC,"w").write(text)
    t=time.time(); sp.run(["systemctl","restart",U],check=True); return wait_up(t)
class MTC:
    """25 fps quarter frames on a private port wired to the compositor only."""
    def __init__(s):
        import rtmidi
        if not hasattr(MTC,"dev"): MTC.dev=rtmidi.MidiOut(name="critmtc"); MTC.dev.open_virtual_port("out")
        s.o=MTC.dev; s.run=False; c=sh(os.environ.get("COV_AS","runuser -u cuems -- ")+"aconnect -l"); d=re.search(r"client (\d+): 'cuems-videocomposer'",c).group(1); m=re.search(r"client (\d+): 'critmtc'",c).group(1)
        r=sp.run(["aconnect",m+":0",d+":0"],capture_output=True,text=True); assert r.returncode==0 or "already" in r.stderr,r.stderr
    def play(s,start=0):
        s.stop(); s.f0=start; h,mi,se,fr=start//90000,start//1500%60,start//25%60,start%25
        s.o.send_message([0xF0,0x7F,0x7F,1,1,h|32,mi,se,fr,0xF7]); time.sleep(.02)
        s.run=True; s.t0=time.time(); s.th=threading.Thread(target=s._go,daemon=True); s.th.start()
    def _go(s):
        t0,m0=s.t0,time.monotonic(); q=0
        while s.run:
            p=q%8; n=s.f0+(q//8)*2; f,se,mi,h=n%25,n//25%60,n//1500%60,n//90000
            s.o.send_message([0xF1,(p<<4)|[f&15,f>>4,se&15,se>>4,mi&15,mi>>4,h&15,(h>>4)|2][p]]); q+=1
            d=m0+q*.01-time.monotonic()
            if d>0: time.sleep(d)
    def pos(s,t): return s.f0+(t-s.t0)*25
    def stop(s):
        if s.run: s.run=False; s.th.join()
def snap(n=None):
    n=n or len({O1,O2}&set(connected()))  # one file per driven output; a listed but unplugged one writes none
    for f in glob.glob(SN+"/*"): os.remove(f)
    t=time.time(); os.kill(pid(),signal.SIGUSR2)
    for _ in range(100):
        time.sleep(.1); fs=glob.glob(SN+"/*.ppm")
        if len(fs)>=n and all(os.path.getsize(f)>6220000 for f in fs): break
    else: raise RuntimeError(f"snapshot: {fs}")
    time.sleep(.2); im={}
    for f in fs:
        d=open(f,"rb").read(); m=re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s",d); im[os.path.basename(f).rsplit("-",1)[0]]=(int(m[1]),int(m[2]),d[m.end():])
    return t,im
def px(im,x,y): w,h,d=im; o=(int(y)*w+int(x))*3; return tuple(d[o:o+3])
def code(im,x0=0,y0=0,w=1920):
    c=w/48
    def L(i):
        x,y=x0+c+c*(i+.5),y0+c*1.5; return sum(sum(px(im,x+a,y+b)) for a in(-2,0,2) for b in(-2,0,2))/27
    wh,bl=L(0),L(1)
    if wh-bl<80: return None
    b=[int(L(2+i)>(wh+bl)/2) for i in range(21)]
    return int("".join(map(str,b[:20])),2) if sum(b[:20])%2==b[20] else None
def load(f,i,loop=1,follow=1,vis=1,wait=1.5):
    t=time.time(); send("layer/load",M+f,i)
    for _ in range(100):
        j=jr(t); 
        if any(i in l and ("load complete" in l.lower() or "load failed" in l.lower()) for l in j): break
        time.sleep(.1)
    send(f"layer/{i}/loop",loop); send(f"layer/{i}/mtcfollow",follow)
    if vis: send(f"layer/{i}/visible",1)
    time.sleep(wait)
def unload(*ids):
    for i in ids: send("layer/unload",i)
    time.sleep(1)
def black(im): d=im[2]; return max(d[::997])<8
def cad(since):
    out={}
    for l in jr(since):
        if "CadenceStats: final" in l:
            k=dict(re.findall(r"(\w+)=([^\s{]+)",l)); h={int(a):int(b) for a,b in re.findall(r"(\d+):(\d+)",re.search(r"holds\{([^}]*)",l)[1])}
            out[k["output"]+"/"+k["layer"]]={**{x:float(k[x]) for x in("fps","hz","presents","changes","outsideA","skipped","back","wraps","disc")},"holds":h}
    return out
def cad_ok(c,n=1):
    import math
    if len(c)<n: return False
    return all(max(v["holds"])<math.ceil(v["hz"]/v["fps"])+2 and v["skipped"]<.01*max(v["changes"],1) and v["back"]<=v["wraps"] for v in c.values())
def playing(m,i="p",dt=5,fps=25,out=O1):
    r=[]
    for _ in range(2):
        t,im=snap(); r.append((round(m.pos(t)*fps/25,2),code(im[out]))); time.sleep(dt)
    return r
def fit(f,i,out=O1,**k): load(f,i,**k); send(f"layer/{i}/fit_output",out); time.sleep(.5)
def c01():
    t=time.time(); up=restart(); time.sleep(max(0,60-up)); e=jr(t,"-p err"); ok=sh(f"systemctl is-active {U}")=="active" and not e and all(map(os.path.exists,("/run/cuems/display.conf","/run/cuems/videocomposer.caps")))
    return ok,dict(up_s=up,err=e,nrestarts=sh(f"systemctl show -p NRestarts --value {U}"))
def c02():
    m=MTC(); fit("a25.mp4","c02",loop=0); m.play(); r=[]
    for s in(10,30,50):
        time.sleep(max(0,m.t0+s-time.time())); t,im=snap(); r.append((round(m.pos(t),2),code(im[O1])))
    m.stop(); unload("c02"); return all(b is not None and abs(b-int(a))<=1 for a,b in r),r
def c04():
    m=MTC(); fit("a25.mp4","c04",loop=0); m.play(); time.sleep(20); m.stop(); ts=time.time(); time.sleep(2); t,im=snap(); held=code(im[O1]); stop_at=m.pos(ts)
    m.play(1000); time.sleep(2); t,im=snap(); a=(round(m.pos(t),2),code(im[O1])); m.stop(); m.play(250); time.sleep(2); t,im=snap(); b=(round(m.pos(t),2),code(im[O1])); m.stop(); unload("c04")
    return held is not None and abs(held-int(stop_at))<=1 and all(y is not None and abs(int(x)-y)<=1 for x,y in(a,b)),dict(stopped_at=stop_at,held=held,forward=a,back=b)
def c05(sec=300):
    m=MTC(); t=time.time(); m.play(); time.sleep(1); fit("a60.mp4","c05"); time.sleep(sec); unload("c05"); m.stop(); time.sleep(1); c=cad(t); return cad_ok(c) and all(v["wraps"]>=sec//20-1 for v in c.values()),c
def c06():
    m=MTC(); m.play(); r={}; bad=[]
    for n in range(1,21):
        fit("a25.mp4","c06",wait=.8); t,im=snap(); seen=code(im[O1]); unload("c06"); t,im=snap()
        if not black(im[O1]) or seen is None: bad.append((n,seen))
        r[n]=rss()
    m.stop(); return not bad and r[20]<=1.1*r[2],dict(rss2=r[2],rss20=r[20],bad=bad)
def edges(im):
    w,h,d=im; row=lambda y:[x for x in range(w) if d[(y*w+x)*3]>127]; pts=[(x,y) for y in range(h) for x in (lambda r:(r[0],r[-1]) if r else ())(row(y))]
    return dict(left=min(pts),right=max(pts),top=min(pts,key=lambda p:(p[1],p[0])),bottom=max(pts,key=lambda p:(p[1],p[0]))) if pts else None
def c07():
    import math
    m=MTC(); m.play(); load("white.mp4","c07"); send("layer/c07/scale",.5,.5); send("layer/c07/position",-960,100); time.sleep(1); t,im=snap(); a=edges(im[O1])
    exp=dict(l=480,r=1439,t=370,b=909); ok1=a and max(abs(a["left"][0]-480),abs(a["right"][0]-1439),abs(a["top"][1]-370),abs(a["bottom"][1]-909))<=2
    send("layer/c07/position",-960,0); send("layer/c07/rotation",30.0); time.sleep(1); t,im=snap(); b=edges(im[O1]); A=math.radians(30); P=[(960+x*math.cos(A)-y*math.sin(A),540+x*math.sin(A)+y*math.cos(A)) for x,y in((-480,-270),(480,-270),(480,270),(-480,270))]
    P2=[(x,1080-y) for x,y in P]; err=lambda Q:max(min(math.dist(q,b[k]) for k in b) for q in Q) if b else None
    unload("c07"); m.stop(); e=min(err(P),err(P2)); return bool(ok1 and e<=2),dict(scale_pos=a,expected=exp,rot=b,rot_expected=[(round(x),round(y)) for x,y in P],rot_err_px=round(e,1))
def c08():
    m=MTC(); m.play(); fit("red.mp4","bg"); send("layer/bg/zorder",2); fit("white.mp4","fg"); send("layer/fg/zorder",1); t,im=snap(); w=px(im[O1],960,540); send("layer/fg/visible",0); time.sleep(.5); t,im=snap(); r=px(im[O1],960,540)
    send("layer/fg/visible",1); send("layer/fg/opacity",.5); time.sleep(.7); t,im=snap(); p=px(im[O1],960,540); e=[(a+b)/2 for a,b in zip(w,r)]; unload("bg","fg"); m.stop(); return max(abs(a-b) for a,b in zip(p,e))<=3,dict(fg=w,bg=r,mix=p,expected=e)
def c09():
    m=MTC(); m.play(); fit("red.mp4","r"); fit("white.mp4","w"); r={}
    for zr,zw in((1,2),(2,1)): send("layer/r/zorder",zr); send("layer/w/zorder",zw); time.sleep(.6); t,im=snap(); r[f"red={zr} white={zw}"]=px(im[O1],960,540)
    unload("r","w"); m.stop(); v=list(r.values()); return v[0][1]<60 and v[1][1]>200,r
def c10():
    m=MTC(); t=time.time(); m.play(); time.sleep(1); fit("a60.mp4","c10"); time.sleep(60); unload("c10"); m.stop(); time.sleep(1); c=cad(t); return cad_ok(c),c
def fmt(f,dur,step=5):
    m=MTC(); t=time.time(); fit(f,"f",loop=0); m.play(); time.sleep(2); r=playing(m,dt=step); time.sleep(dur-2*step-2); t2,im=snap(); last=(round(m.pos(t2),2),code(im[O1])); unload("f"); m.stop(); e=jr(t,"-p err"); bad=[l for l in jr(t) if re.search("failed|error",l,re.I) and "0 failed" not in l][:5]
    v=[x[1] for x in r+[last]]; return None not in v and v[0]<v[1]<v[2] and not e,dict(mtc_vs_frame=r+[last],err=e,other=bad)
def c11(): return fmt("hevc25.mp4",30)
def c12(): return fmt("prores25.mov",30)
def c13(): return fmt("seq/f%05d.png",28)
def c14():
    m=MTC(); m.play(); fit("still.png","s"); t,im=snap(); raw=sp.run(["ffmpeg","-v","error","-i",M+"still.png","-f","rawvideo","-pix_fmt","rgb24","-"],capture_output=True).stdout; d=im[O1][2]; unload("s"); m.stop()
    diff=[abs(a-b) for a,b in zip(d[::301],raw[::301])]; return len(d)==len(raw) and max(diff)<=2,dict(max=max(diff),over2=sum(x>2 for x in diff)/len(diff))
def c15():
    m=MTC(); m.play(); fit("red.mp4","r",O1); fit("white.mp4","w",O2); t,im=snap(); pts=[(5,5),(960,540),(1914,1074)]; a=[px(im[O1],*p) for p in pts]; b=[px(im[O2],*p) for p in pts]; unload("r","w"); m.stop(); return all(x[1]<60 and x[0]>200 for x in a) and all(min(x)>200 and max(x)-min(x)<=4 for x in b),dict(o1=a,o2=b)
def c16():
    r={}; W=240
    for g in(1.0,.4545,2.2):
        restart(conf(1920-W,f"blend=0,{W},0,0,{g}\n",f"blend={W},0,0,0,{g}\n")); m=MTC(); m.play(); load("white.mp4","w"); send("layer/w/scale",2.2,2.2); time.sleep(1); t,im=snap()
        v=[(px(im[O1],1920-W+x,540)[1],px(im[O2],x,540)[1]) for x in range(2,W-2)]; s=[a+b for a,b in v]; li=[(a/255)**2.2+(b/255)**2.2 for a,b in v]; r[g]=dict(sum_min=min(s),sum_max=max(s),light_min=round(min(li),3),light_max=round(max(li),3),mid=v[len(v)//2]); unload("w"); m.stop()
    restart(conf()); return r[1.0]["sum_max"]-r[1.0]["sum_min"]<=4,r
def c17():
    restart(conf(x1="color_gamma=2.0\ncolor_contrast=0.8\n")); m=MTC(); m.play(); fit("gray.mp4","a",O1); fit("gray.mp4","b",O2); t,im=snap(); b=px(im[O2],960,540); a=px(im[O1],960,540); sp.run
    e=[255*max(0,((x/255-.5)*.8+.5))**.5 for x in b]; unload("a","b"); m.stop(); restart(conf()); return max(abs(x-y) for x,y in zip(a,e))<=2,dict(plain=b,adjusted=a,expected=[round(x,1) for x in e])
def c19():
    m=MTC(); t=time.time(); p=pid(); m.play(); time.sleep(1); fit("a60.mp4","k"); time.sleep(5); t1=time.time(); send("layer/load",M+"nope.mp4","x"); d=None
    while time.time()-t1<10 and d is None: d=next((round(time.time()-t1,1) for l in jr(t1) if "Async load failed" in l),None); time.sleep(.2)
    time.sleep(8); unload("k"); m.stop(); time.sleep(1); c=cad(t); return d is not None and pid()==p and cad_ok(c),dict(logged_after_s=d,cad=c)
def c20():
    import random,socket; random.seed(1); m=MTC(); t=time.time(); p=pid(); m.play(); time.sleep(1); fit("a60.mp4","k"); time.sleep(4); s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
    for n in range(1000):
        s.sendto([bytes(random.randrange(256) for _ in range(random.randrange(1,200))),osc.message(f"/videocomposer/layer/no{n}/opacity",.5),osc.message("/videocomposer/layer/k/position","x"),osc.message("/videocomposer/nonsense",n)][n%4],("127.0.0.1",7000)); time.sleep(.01)
    time.sleep(4); unload("k"); m.stop(); time.sleep(1); c=cad(t); return pid()==p and cad_ok(c),dict(same_pid=pid()==p,cad=c)
def c21():
    t=time.time(); p=pid(); os.kill(p,9); time.sleep(1); up=None
    while time.time()-t<60:
        if sh(f"systemctl is-active {U}")=="active" and pid() not in(0,p): up=round(time.time()-t,1); break
        time.sleep(.2)
    loop=wait_up(t); m=MTC(); fit("a25.mp4","k"); m.play(); time.sleep(2); r=playing(m,dt=2); m.stop(); unload("k"); return bool(up and up<=30 and r[0][1] is not None and r[1][1]>r[0][1]),dict(active_s=up,loop_s=round(loop,1),frames=r)
def c18():
    if not os.environ.get("COV_PROJECT"): return c18_lockfile()
    import asyncio,websockets
    async def ed(a,v=None):
        async with websockets.connect("ws://127.0.0.1:9092",max_size=None) as ws:
            await ws.send(json.dumps({"action":a,"value":v})); end=time.time()+60
            while time.time()<end:
                x=await asyncio.wait_for(ws.recv(),60)
                if isinstance(x,bytes): continue
                x=json.loads(x)
                if x.get("type")==a: return x["value"]
                if x.get("type")=="error": raise RuntimeError(x)
    pl=asyncio.run(ed("project_list")); u=[k for p in pl for k,v in p.items() if os.environ["COV_PROJECT"] in json.dumps(v)][0]; asyncio.run(ed("project_ready",u)); time.sleep(3); lock=os.path.exists("/tmp/cuems.show.lock")
    m=MTC(); m.play(); fit("white.mp4","w"); time.sleep(1); t,a=snap(); t1=time.time(); send("display/blend",O1,400.,0.,0.,0.,2.2); time.sleep(1); t,b=snap(); l=[x[:140] for x in jr(t1) if "REFUSED" in x]; m.stop(); unload("w"); asyncio.run(ed("project_unload")); time.sleep(2)
    return lock and a[O1][2]==b[O1][2] and px(a[O1],960,540)[0]>200 and bool(l),dict(lock=lock,same=a[O1][2]==b[O1][2],centre=px(a[O1],960,540),log=l,unlocked=not os.path.exists("/tmp/cuems.show.lock"))
def c18_lockfile():
    """Variant, not the critical case: the show lock is created by hand. A lock that already exists is never touched."""
    lock="/tmp/cuems.show.lock"
    if os.path.exists(lock): raise RuntimeError("a project is loaded: show lock present")
    m=MTC(); m.play(); fit("white.mp4","w"); time.sleep(1); t,a=snap()
    open(lock,"x").close()
    try: t1=time.time(); send("display/blend",O1,400.,0.,0.,0.,2.2); send("display/region",O1,0,0,1920,1080); time.sleep(1); t,b=snap(); l=[x[:140] for x in jr(t1) if "REFUSED" in x]
    finally: os.remove(lock)
    m.stop(); unload("w"); return a[O1][2]==b[O1][2] and bool(l),dict(variant="lockfile",log=l)
CASES=["c01","c02","c04","c05","c06","c07","c08","c09","c10","c11","c12","c13","c14","c15","c16","c17","c18","c19","c20","c21"]
