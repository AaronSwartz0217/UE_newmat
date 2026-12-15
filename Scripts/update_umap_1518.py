import json, unreal
from collections import Counter

MAP = "/Game/NibsFFFFFFFFFFFFFFFFFFF/Untitled"
DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/1518最终"
CFG = json.load(open(r"D:/nibs/Saved/NibsT08/umap_element_skin_config.json", encoding="utf-8"))

by_actor = {}
for r in CFG["rows"]:
    a = by_actor.setdefault(r["actor"], {"mesh": r["mesh"].split(".")[0], "slots": []})
    a["slots"].append({
        "slot": r["slot"],
        "element": r["element_material"],
        "element_path": r["element_material_path"],
        "orig_hex": r["orig_color_hex"],
    })

world = unreal.EditorLoadingAndSavingUtils.load_map(MAP)
out = {"map": MAP, "actors": [], "errors": []}
if world is None:
    out["errors"].append("load_map_failed")
else:
    for act in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        comps = list(act.get_components_by_class(unreal.SkeletalMeshComponent))
        if not comps:
            continue
        comp = comps[0]
        try:
            old_mesh = comp.get_editor_property("skeletal_mesh_asset")
        except Exception:
            old_mesh = None
        if old_mesh is None:
            continue
        old_path = old_mesh.get_path_name()
        if "/yyyy/" not in old_path:
            continue
        base = old_path.split("/")[-1].split(".")[0]
        cfg = None
        for an, rec in by_actor.items():
            if rec["mesh"] == base:
                cfg = rec
                break
        if cfg is None:
            continue
        new_mesh = unreal.load_asset(DST_DIR + "/" + base)
        if new_mesh is None:
            out["errors"].append("%s: new mesh not found" % base)
            continue
        old_ovs = list(comp.get_editor_property("override_materials"))
        elem_names = []
        for o in old_ovs:
            if o is not None:
                elem_names.append(o.get_name())
        if not elem_names:
            elem_names = [s["element"] for s in cfg["slots"]]
        cnt = Counter(elem_names)
        elem_name = cnt.most_common(1)[0][0]
        elem_path = None
        for s in cfg["slots"]:
            if s["element"] == elem_name:
                elem_path = s["element_path"].split(".")[0]
                break
        elem_mat = unreal.load_asset(elem_path) if elem_path else None
        if elem_mat is None:
            out["errors"].append("%s: element mat not found %s" % (base, elem_path))
            continue

        comp.set_editor_property("skeletal_mesh_asset", new_mesh)
        comp.set_editor_property("override_materials", [None, elem_mat])

        # 读回确认
        chk_mesh = comp.get_editor_property("skeletal_mesh_asset")
        chk_ovs = list(comp.get_editor_property("override_materials"))
        out["actors"].append({
            "actor": act.get_name(),
            "mesh": base,
            "old_mesh": old_path,
            "new_mesh": chk_mesh.get_path_name() if chk_mesh else None,
            "override_slots": [None if m is None else m.get_name() for m in chk_ovs],
            "element": elem_name,
            "all_elements_in_scene": sorted(cnt.keys()),
            "old_slots_count": len(old_ovs),
        })

    saved = False
    try:
        saved = bool(unreal.EditorLoadingAndSavingUtils.save_map(world, MAP))
    except Exception as e:
        out["errors"].append("save_map exception: %s" % e)
    if not saved:
        try:
            saved = bool(unreal.EditorLoadingAndSavingUtils.save_current_level())
        except Exception as e:
            out["errors"].append("save_current_level exception: %s" % e)
    out["saved"] = saved

json.dump(out, open(r"D:/nibs/Saved/NibsT08/update_umap_1518.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print("UPDATE_UMAP_1518_DONE actors=%d errors=%d saved=%s" % (len(out["actors"]), len(out["errors"]), out.get("saved")))
