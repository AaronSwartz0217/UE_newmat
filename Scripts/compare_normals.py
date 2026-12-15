import unreal, json, os

SRC = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx"
BAKED = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxxbaked"
out = []
for name in ["Beholder_SK", "ChestMonster_SK", "FlyingDemon_SK", "SK_BlueSlime",
             "SK_FlameKnight", "SK_LittleDemon", "SK_SkeletonMage1", "SK_StarFish", "WormMonster_SK"]:
    raw = unreal.NibsT08GeoAuditLibrary.compare_render_normals(SRC + "/" + name, BAKED + "/" + name)
    rec = json.loads(raw)
    rec["name"] = name
    out.append(rec)
with open(r"D:\nibs\Saved\NibsT08\compare_normals_xxxx.json", "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=2)
print("COMPARE_NORMALS_DONE")
