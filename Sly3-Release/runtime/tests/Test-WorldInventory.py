"""Reproduce the native Windows Test World checks for inventory placement.
Pass the game executable and extracted data directory in that order.
Python 3.10+ and Pillow are required. Separate profiles and raw captures
use a fresh directory under the optional third argument or the system temp folder. No project or mod is needed.
"""
from pathlib import Path
from PIL import Image
import hashlib, csv, json, os, re, subprocess, sys, tempfile
game, data = map(lambda value: Path(value).resolve(),sys.argv[1:3])
root = Path(tempfile.mkdtemp(prefix="actor-run-",dir=Path(sys.argv[3]).resolve(strict=True) if len(sys.argv)>3 else None))
print(root,flush=True)
evidence = {"sha256":hashlib.sha256(game.read_bytes()).hexdigest(),"frames":0,"cases":{}}
def evidence_write():
    (root/"summary.json").write_text(json.dumps(evidence,indent=2),encoding="utf-8")
evidence_write()
def replay(name, steps, frames, shots=(), press="", env=None):
    out = root / name
    out.mkdir()
    (out/"profile").mkdir()
    (out/"mods").mkdir()
    opts = {k:v for k,v in os.environ.items() if not k.startswith(("SLY","CANE"))}
    opts.update(SLY3_INVENTORY_TRACE="1",SLY3_PLAYERTRACE="trace.csv",
                SLY2N_TESTKEYS=",".join(f"{key}@{frame}+{n}" for key,frame,n in steps))
    if shots: opts.update(SLY2N_SHOTAT=",".join(map(str,shots)))
    if env: opts.update(env)
    argv = [game,"--data-dir",data,"--user-dir",out/"profile","--mods",out/"mods","--mod-test-world",
        "--no-mod-packages","--headless","--fixed-dt","--renderer","opengl","--size","1280x720",
        "--screenshot","last.png","--frames",str(frames)]
    if press: argv += ["--press",press]
    (out/"input.json").write_text(json.dumps({"argv":list(map(str,argv)),"env":{k:v for k,v in opts.items() if k.startswith("SLY")}},indent=2))
    with (out/"game.log").open("wb") as stream:
        call = subprocess.run(argv, cwd=out, env=opts, stdout=stream, stderr=subprocess.STDOUT,
            timeout=300,creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
    log=(out/"game.log").read_text(errors="replace")
    print(name,call.returncode,flush=True)
    evidence["cases"][name]={"frames":frames,"returncode":call.returncode,"captures":len(shots)}
    evidence["frames"]+=frames
    evidence_write()
    assert call.returncode == 0 and "native test floor ready" in log and f"{frames} frames: update" in log, log[-950:]
    with (out/"trace.csv").open() as stream: trace = {int(row["f"]):row for row in csv.DictReader(stream)}
    return log,trace

# Move laterally to leave each item standing, inspect both the ghost and dropped object.
steps = []
shots = []
for k in range(7):
    n = 55+k*55
    steps.append((78,n,1))
    if k: steps.append((262,n+3,1))
    steps += [(257,n+7,1),(257,n+13,1),(256,n+17,1)]
    if k<6: steps.append((68,n+20,32))
    shots += [n+10,n+19]
steps += [(70,445,1)]
log,trace = replay("all",steps,600,shots)
entries=re.findall(r"inventory: place index=(\d+) id=\d+ xyz=([-.\d]+),([-.\d]+),([-.\d]+)",log)
assert [int(a[0]) for a in entries] == list(range(7)),entries
assert "mode=play" in log
assert max(abs(float(trace[frame][key])) for frame in range(55,432) for key in ["x","y"]) < 2.0
x,y,z=entries[0][1:]
print("Placement",x,y,z,flush=True)
for i in range(7):
    n = 55+i*55
    image=Image.open(next((root/"all").glob(f"frame_{n+10:06}_*.png"))).convert("RGB")
    mint=sum(1 for r,g,b in image.crop((255,543,1024,690)).getdata() if g>170 and b>110 and r<110)
    assert mint>100, f"Missing placement help for item {i}"
    assert max(max(c) for c in image.crop((625,344,655,374)).getdata()) >= 230
    placed=Image.open(next((root/"all").glob(f"frame_{n+19:06}_*.png"))).convert("RGB")
    pixels=0
    for py in range(181,410):
        for px in range(560,730):
            if sum(abs(v-u) for u,v in zip(image.getpixel((px,py)),placed.getpixel((px,py)))) > 42:
                pixels+=1
    print(i,"mint",mint,"changed model pixels",pixels)
    assert pixels>200

def choose(k):
    return [(78,55,1)] + [(262,58+3*j,1) for j in range(k)] + [(257,81,1),(257,87,1)]
# Validate the actual geometry supports the character and removing it releases the player.
log,trace=replay("stack",choose(0)+[(257,94,1),(70,100,1),(341,169,2),(90,169,1)],225,[96,158,219],
    env={"SLY3_SETPOS":f"110:{x} {y} 397"})
assert log.count("inventory: place index=0")==2 and log.count("inventory: remove index=0")==1
high,low=float(trace[161]["z"]),float(trace[217]["z"])
print("Stack heights",high,low,flush=True)
assert high>320 and abs(high-low-132)<6
for k in [2,3]:
    log,trace=replay("pickup"+str(k),choose(k)+[(70,94,1)],164,[107,141],
        env={"SLY3_SETPOS":f"108:{x} {y} 85"})
    if k==2: assert "inventory: collect count=1" in log
    else:
        vz=max(float(trace[t]["vz"]) for t in range(108,150))
        print("Spring velocity",vz,flush=True)
        assert "inventory: spring id=" in log and vz>800
for k,hits in [(5,2),(6,6)]:
    log,trace=replay("target"+str(k),choose(k)+[(70,94,1)],394,[107,220,356],
        press=",".join(f"SQUARE@{f}+2" for f in range(185,383,21)))
    assert log.count(f"inventory: hit index={k} ") == hits
    assert f"inventory: remove index={k} " in log
log,trace = replay("companion",choose(4)+[(70,94,1)],210,[84,96,173])
def green(frame):
    image = Image.open(next((root/"companion").glob(f"frame_{frame:06}_*.png"))).convert("RGB")
    pixels=[(x,y) for x in range(400,730) for y in range(244,460) if (lambda r,g,b: 33<r<89 and 115<g and b>110 and g>r*1.8 and b*1.05<g<b*1.3)(*image.getpixel((x,y)))]
    assert len(pixels)>200
    return (len(pixels),sum(x for x,y in pixels)/len(pixels),sum(y for x,y in pixels)/len(pixels))
a,b=green(96),green(173)
print("companion change",a,b,flush=True)
assert a[2]+10<b[2] and b[0]>a[0]
log,trace = replay("boss-push",choose(6)+[(70,94,1)],280,[199,220,260])
assert "inventory: boss push" in log
speed=min(float(row["vy"]) for row in trace.values())
print("player impulse",speed,flush=True)
assert speed < -100
log,trace = replay("blocked",choose(0)[:-1]+[(83,85,36),(257,123,1),(70,140,1)],156,[82,124])
assert "blocked=1" in log and "inventory: place" not in log and "error=1" in log
# 128 solid slots with a 129th attempt, undo and immediate slot reuse.
steps=[(78,55,1),(257,60,1),(68,64,517),(340,64,517)]
steps += [(257,64+4*k,1) for k in range(129)]
steps += [(341,589,2),(90,589,1),(257,595,1),(70,608,1)]
log,trace = replay("limit",steps,646,[49,58,62,420,577,598,615])
assert log.count("inventory: place index=0")==129
assert "Limiet bereikt (128)" in log
assert "inventory: remove index=0 id=128" in log
assert "place index=0 id=129" in log
assert "mode=play" in log
shot=next((root/"limit").glob("frame_000062_*.png"))
im=Image.open(shot).convert("RGB")
mint=sum(1 for r,g,b in im.crop((255,543,1024,690)).getdata() if g>170 and b>110 and r<110)
print("Mint HUD pixels after boot",mint)
assert mint>100
evidence["status"]="PASS"
evidence_write()
print("PASS",root)
