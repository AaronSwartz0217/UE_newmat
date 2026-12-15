import unreal, json
DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/1518最终"
AR = unreal.AssetRegistryHelpers.get_asset_registry()
out = {"meshes": [], "materials": {}, "textures": {}, "errors": []}
eal = unreal.EditorAssetLibrary
for a in sorted(eal.list_assets(DST_DIR, recursive=True, include_folder=False)):
    obj = unreal.load_asset(a)
    cls = obj.get_class().get_name() if obj else "NONE"
    if cls == "SkeletalMesh":
        rec = {"asset": a, "slots": []}
        for m in obj.get_editor_property("materials"):
            mi = m.get_editor_property("material_interface")
            rec["slots"].append({
                "slot_name": str(m.get_editor_property("material_slot_name")),
                "imported_slot_name": str(m.get_editor_property("imported_material_slot_name")),
                "material": mi.get_path_name() if mi else None,
                "material_slot_name2": str(m.get_editor_property("material_slot_name")) if hasattr(m, "material_slot_name") else None,
            })
        rec["num_sections_api"] = [n for n in dir(obj) if "section" in n.lower() or "lod" in n.lower()]
        out["meshes"].append(rec)
    elif cls == "Material":
        pkg = a.split(".")[0]
        deps = [str(x).split(".")[0] for x in (AR.get_dependencies(pkg, unreal.AssetRegistryDependencyOptions()) or [])]
        out["materials"][a] = deps
    elif cls == "Texture2D":
        rec = {"class": cls}
        for p in ("srgb", "compression_settings", "lod_group", "mip_gen_settings", "address_x", "address_y"):
            try:
                rec[p] = str(obj.get_editor_property(p))
            except Exception as e:
                rec[p] = "ERR"
        out["textures"][a] = rec
json.dump(out, open(r"D:/nibs/Saved/NibsT08/recheck_1518.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print("RECHECK_1518_DONE", len(out["meshes"]), len(out["materials"]), len(out["textures"]))
