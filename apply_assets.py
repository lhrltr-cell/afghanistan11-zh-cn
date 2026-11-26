"""Apply Chinese translations into the Unity asset files.
Reads ORIGINAL files from the backup folder, writes patched files into the game's A11_Data."""
import json, re, os, glob, sys, collections
sys.path.insert(0, os.path.dirname(__file__))
from common import load, D, GAME_DIR
from collect import WL  # same whitelist used for extraction

BACKUP = os.path.join(GAME_DIR, "_汉化备份_原版文件")
HERE = os.path.dirname(__file__)

tr = {}
for f in sorted(glob.glob(os.path.join(HERE, "tr", "t*.json"))):
    tr.update(json.load(open(f, encoding="utf-8")))
_units = json.load(open(os.path.join(HERE, "mb_units_sorted.json"), encoding="utf-8"))
for f in sorted(glob.glob(os.path.join(HERE, "tr", "i*.json"))):
    for k, v in json.load(open(f, encoding="utf-8")).items():
        tr[_units[int(k)]] = v
print("translations loaded:", len(tr))

TOKENS = re.compile(r"\{[^}]*\}|<[^>]+>|[@#$%]|\\n|\n")
def tokens_ok(en, zh):
    a = collections.Counter(TOKENS.findall(en)); b = collections.Counter(TOKENS.findall(zh))
    # newlines may differ; braces/tags must match exactly
    for k in set(a) | set(b):
        if k in ("\n", "\\n", "#", "%", "$", "@"):
            continue
        if a[k] != b[k]:
            return False
    return True

bad = [k for k, v in tr.items() if not tokens_ok(k, v) and "userhandover" not in k]
if bad:
    print("TOKEN MISMATCH (skipped):")
    for k in bad: print("  ", repr(k), "->", repr(tr[k])); tr.pop(k)

# load from backup so the script is re-runnable
env = load(path=BACKUP)
# backup lacks resS/resource files, not needed for MonoBehaviours/Fonts

hits = collections.Counter(); changed_objs = 0

def walk(v, path):
    """returns new value (or same object) with replacements applied"""
    global hits
    if isinstance(v, str):
        k = re.sub(r"\[\d+\]", "[]", path)
        if WL.match(k) and v in tr and tr[v] != v:
            hits[k] += 1
            return tr[v]
        return v
    if isinstance(v, dict):
        for kk in list(v.keys()):
            v[kk] = walk(v[kk], f"{path}.{kk}" if path else kk)
        return v
    if isinstance(v, list):
        for i in range(len(v)):
            v[i] = walk(v[i], f"{path}[{i}]")
        return v
    return v

SKIP = {"m_GameObject", "m_Script", "m_Enabled", "m_EditorHideFlags", "m_EditorClassIdentifier", "m_Name"}
CJK = ["Microsoft YaHei", "Microsoft YaHei UI", "SimHei", "SimSun"]
for o in env.objects:
    t = o.type.name
    if t == "MonoBehaviour":
        try:
            tree = o.read_typetree()
        except Exception:
            continue
        before = json.dumps(tree, ensure_ascii=False, default=str)
        for k in list(tree.keys()):
            if k in SKIP: continue
            tree[k] = walk(tree[k], k)
        if json.dumps(tree, ensure_ascii=False, default=str) != before:
            o.save_typetree(tree); changed_objs += 1
    elif t == "Font":
        tree = o.read_typetree()
        names = tree.get("m_FontNames") or []
        if not any(n in names for n in CJK):
            tree["m_FontNames"] = names + CJK
            o.save_typetree(tree); changed_objs += 1

print("changed objects:", changed_objs)
for k, v in hits.most_common(): print(f"  {v:5d} {k}")

out = sys.argv[1] if len(sys.argv) > 1 else D
os.makedirs(out, exist_ok=True)
n = 0
for name, f in env.files.items():
    if getattr(f, "is_changed", False):
        dst = os.path.join(out, os.path.basename(name))
        data = f.save()
        open(dst, "wb").write(data); n += 1
        print("wrote", os.path.basename(name), len(data))
print("files written:", n)
