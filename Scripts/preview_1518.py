import json, unreal

CFG = json.load(open(r"D:/nibs/Saved/NibsT08/umap_element_skin_config.json", encoding="utf-8"))
COLORS = {}
for r in CFG["rows"]:
    COLORS.setdefault(r["mesh"].split(".")[0], [])
    h = "#" + r["orig_color_hex"]
    if h not in COLORS[r["mesh"].split(".")[0]]:
        COLORS[r["mesh"].split(".")[0]].append(h)

SRC_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx"
mel = unreal.EditorAssetLibrary
assets = mel.list_assets(SRC_DIR, recursive=False, include_folder=False)
meshes = []
for a in assets:
    obj = unreal.load_asset(a)
    if obj is not None and obj.get_class().get_name() == "SkeletalMesh":
        meshes.append(a.split(".")[-1])
meshes.sort()

out = {"tests": []}
for tol in [4, 8, 12]:
    rec = {"tolerance": tol, "meshes": []}
    for name in meshes:
        base = name.split(".")[0]
        o = unreal.NibsT08BakeOptions()
        o.set_editor_property("dual_zone", True)
        o.set_editor_property("effect_zone_colors", COLORS.get(base, []))
        o.set_editor_property("color_tolerance", tol)
        prev = unreal.NibsT08UnwrapLibrary.preview_special_zone(SRC_DIR + "/" + name, o)
        if isinstance(prev, tuple):
            c = [x for x in prev if x is not None and not isinstance(x, bool)]
            prev = c[-1] if c else None
        rec["meshes"].append({
            "name": name,
            "requested": COLORS.get(base, []),
            "effect_faces": prev.get_editor_property("effect_faces") if prev else None,
            "base_faces": prev.get_editor_property("base_faces") if prev else None,
            "total_faces": prev.get_editor_property("total_faces") if prev else None,
            "matched": [str(x) for x in prev.get_editor_property("matched_colors")] if prev else None,
            "missing": [str(x) for x in prev.get_editor_property("missing_colors")] if prev else None,
            "counts": [int(x) for x in prev.get_editor_property("matched_color_faces")] if prev else None,
            "message": str(prev.get_editor_property("message")) if prev else "none",
        })
    out["tests"].append(rec)

json.dump(out, open(r"D:/nibs/Saved/NibsT08/preview_1518.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print("PREVIEW_1518_DONE")
