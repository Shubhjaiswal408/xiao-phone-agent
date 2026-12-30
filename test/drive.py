"""Use the XIAO's web page API while it is connected to fake_adbd.py. Usage: drive.py TASK"""
import json, sys, time, urllib.error, urllib.request
from pathlib import Path
url = (Path(__file__).resolve().parent.parent / "build/page_url.txt").read_text()
base, token = url.split("/#")
def call(path, data=None, tok=token):
    r = urllib.request.Request(base + path, data=None if data is None else data.encode(), headers={"X-Token": tok, "Content-Type": "text/plain"})
    try:
        with urllib.request.urlopen(r, timeout=15) as f: return f.status, f.read()
    except urllib.error.HTTPError as e: return e.code, e.read()
if __name__ == "__main__":
    print("page", call("/")[0], "| wrong token", call("/api/state", tok="x")[0], call("/api/run", "x", "")[0], "| empty task", call("/api/run", " ")[0])
    print("shot", call("/api/shot.png")[0]); time.sleep(2.5); s = call("/api/shot.png"); print("shot", s[0], len(s[1]), s[1][:4])
    print(call("/api/do", "home"), call("/api/run", sys.argv[1]))
    t = time.time()
    while time.time() - t < 80:
        time.sleep(1); st = json.loads(call("/api/state")[1])
        if not st["running"]: break
    print(f"{time.time()-t:.0f}s", st["phone"], repr(st["problem"])); sys.stdout.reconfigure(encoding="utf-8"); print("\n".join(st["log"]))
