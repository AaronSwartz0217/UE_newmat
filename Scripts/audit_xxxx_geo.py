import unreal, json

out = {}
for key, path in [("src", "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx"),
                  ("baked", "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxxbaked")]:
    raw = unreal.NibsT08GeoAuditLibrary.audit_content_path(path)
    out[key] = json.loads(raw)

with open(r"D:\nibs\Saved\NibsT08\audit_xxxx_geo.json", "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=2)
print("AUDIT_GEO_DONE")
