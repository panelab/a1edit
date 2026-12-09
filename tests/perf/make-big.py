# Builds the edit-core benchmark project (tests/perf/edit-core.json) from
# one made by `a1edit new` on three clips (V1/A1 of three video and three
# audio tracks): the three clips repeated BIG times, spread over the three
# video tracks and their audio, plus BIN more media files (hard links of
# the first) in the Project panel.
#   python3 tests/perf/make-big.py project.a1edit BIG BIN media-folder
import copy, json, os, sys
p, big, nbin, media = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
d = json.load(open(p)); s = d["sequences"][0]["sequence"]
base = list(s["clips"]); length = max(c["start"] + c["duration"] for c in base)
for k in range(1, big):
    for c in base:
        c = copy.deepcopy(c)
        c["id"] += 10 * k; c["link"] += 10 * k
        c["start"] += length * (k // 3); c["track"] += k % 3
        s["clips"].append(c)
s["nextId"] = max(c["id"] for c in s["clips"]) + 1
s["nextLink"] = max(c["link"] for c in s["clips"]) + 1
first = d["media"][0]
for i in range(nbin):
    f = os.path.join(media, "m%04d.mp4" % i)
    if not os.path.exists(f):
        os.link(first["path"], f)
    d["media"].append(dict(first, path=f, relative=""))
json.dump(d, open(p, "w"))
