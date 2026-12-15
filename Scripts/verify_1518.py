import json, unreal

MAP = "/Game/NibsFFFFFFFFFFFFFFFFFFF/Untitled"
DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/1518最终"
AR = unreal.AssetRegistryHelpers.get_asset_registry()
out = {"assets": [], "external_refs": {}, "scene": [], "errors": []}

eal = unreal.EditorAssetLibrary
assets = eal.list_assets(DST_DIR, recursive=True, include_folder=False)
out["asset_count"] = len(assets)

for a in sorted(assets):
    pkg = a.split(".")[0]
    obj = unreal.load_asset(a)
    rec = {"asset": a.split(".")[-1], "path": pkg, "class": obj.get_class().get_name() if obj else None}
    if obj is not None and rec["class"] == "SkeletalMesh":
        rec["slots"] = []
        for m in obj.get_editor_property("materials"):
            mi = m.get_editor_property("material_interface")
            rec["slots"].append({
                "slot_name": str(m.get_editor_property("material_slot_name")),
                "material": mi.get_path_name() if mi else None,
            })
        sk = obj.get_editor_property("skeleton")
        rec["skeleton"] = sk.get_path_name() if sk else None
    out["assets"].append(rec)

    deps = AR.get_dependencies(pkg, unreal.AssetRegistryDependencyOptions()) or []
    ext = []
    for dep in deps:
        d = str(dep).split(".")[0]
        if d.startswith("/Game/NibsFFFFFFFFFFFFFFFFFFF/1518最终"):
            continue
        if d.startswith("/Script/") or d.startswith("/Engine/"):
            continue
        ext.append(d)
    if ext:
        out["external_refs"][rec["asset"]] = ext

world = unreal.EditorLoadingAndSavingUtils.load_map(MAP)
if world is None:
    out["errors"].append("load_map_failed")
else:
    for act in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        comps = list(act.get_components_by_class(unreal.SkeletalMeshComponent))
        if not comps:
            continue
        comp = comps[0]
        mesh = comp.get_editor_property("skeletal_mesh_asset")
        if mesh is None:
            continue
        mp = mesh.get_path_name()
        if "/1518最终/" not in mp:
            continue
        ovs = list(comp.get_editor_property("override_materials"))
        out["scene"].append({
            "actor": act.get_name(),
            "mesh": mp,
            "overrides": [None if o is None else o.get_path_name() for o in ovs],
        })

json.dump(out, open(r"D:/nibs/Saved/NibsT08/verify_1518.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print("VERIFY_1518_DONE assets=%d scene=%d ext=%d" % (len(out["assets"]), len(out["scene"]), len(out["external_refs"])))
