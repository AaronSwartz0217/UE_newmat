import unreal, json, traceback, os

MEL = unreal.MaterialEditingLibrary
eal = unreal.EditorAssetLibrary
AR = unreal.AssetRegistryHelpers.get_asset_registry()

AMAT_DIR = "/Game/A_MaterialShader/ELEMENT"
UV_DIR = "/Game/A_MaterialShader/UV"
MAP = "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/Untitled"
OLD_PREFIXES = ("/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/", "/Game/NibsFFFFFFFFFFFFFFFFFFF/")

PROPS = [
    "base_color", "metallic", "specular", "roughness", "anisotropy",
    "normal", "tangent", "emissive_color", "opacity", "opacity_mask",
    "world_position_offset", "subsurface_color", "ambient_occlusion",
    "refraction", "pixel_depth_offset", "clear_coat", "clear_coat_roughness",
    "displacement", "shading_model", "surface_thickness", "diffuse_color",
]

out = {"materials": [], "map": {"overrides_changed": [], "saved": False}, "errors": []}
AR.scan_paths_synchronous(["/Game/A_MaterialShader", "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF", "/Game/AIAsset/Char"], True)

def prop_enums():
    res = []
    for pn in PROPS:
        p = getattr(unreal.MaterialProperty, "MP_" + pn.upper(), None)
        if p is not None:
            res.append((pn, p))
    return res

def expr_graph(mat):
    seen = {}
    stack = []
    for pn, prop in prop_enums():
        try:
            n = MEL.get_material_property_input_node(mat, prop)
            if n is not None:
                stack.append(n)
        except Exception:
            pass
    while stack:
        e = stack.pop()
        if e is None:
            continue
        k = e.get_path_name()
        if k in seen:
            continue
        seen[k] = e
        try:
            for s in MEL.get_inputs_for_material_expression(mat, e):
                if s is not None and s.get_path_name() not in seen:
                    stack.append(s)
        except Exception:
            pass
    return list(seen.values())

# ---------- 1. 切断 A_MaterialShader/ELEMENT 材质对旧目录材质函数的引用 ----------
def new_mf_for(old_path):
    base = old_path.split("/")[-1].split(".")[0]
    if base in ("MF_T08_DualAxisProjection", "MF_T08_Planar1Tap"):
        return UV_DIR + "/" + base
    return None

assets = sorted(eal.list_assets(AMAT_DIR, recursive=False, include_folder=False))
for a in assets:
    pkg = a.split(".")[0]
    name = pkg.split("/")[-1]
    if not name.startswith("M_"):
        continue
    rec = {"name": name, "path": pkg, "changed": [], "remaining_old": [], "unresolved": [], "saved": False}
    try:
        mat = unreal.load_asset(pkg)
        if mat is None:
            rec["error"] = "load_failed"
            out["materials"].append(rec)
            continue
        exprs = expr_graph(mat)
        rec["expr_reachable"] = len(exprs)
        for e in exprs:
            cls = e.get_class().get_name()
            mf = None
            for prop in ("material_function", "function_definition"):
                try:
                    v = e.get_editor_property(prop)
                    if v is not None:
                        mf = v
                        break
                except Exception:
                    pass
            if cls == "MaterialExpressionMaterialFunctionCall" or (mf is not None and hasattr(mf, "get_path_name")):
                if mf is None:
                    rec["unresolved"].append({"node": e.get_name(), "reason": "null_mf"})
                    continue
                mp = mf.get_path_name().split(".")[0]
                if mp.startswith(OLD_PREFIXES):
                    np = new_mf_for(mp)
                    new_mf = unreal.load_asset(np) if np else None
                    if new_mf is None:
                        rec["unresolved"].append({"node": e.get_name(), "old": mp, "new_path": np})
                        continue
                    ok = False
                    err = None
                    try:
                        e.set_editor_property("material_function", new_mf)
                        ok = True
                    except Exception as exc:
                        err = str(exc)
                    # 校验属性是否生效
                    try:
                        after = e.get_editor_property("material_function")
                        after_p = after.get_path_name() if after is not None else None
                    except Exception:
                        after_p = None
                    rec["changed"].append({"node": e.get_name(), "old": mp, "new": np, "set_ok": ok, "after": after_p, "err": err})
        # 重新编译并保存
        try:
            MEL.recompile_material(mat)
        except Exception as exc:
            rec["recompile_err"] = str(exc)
        try:
            rec["saved"] = bool(eal.save_loaded_asset(mat))
        except Exception as exc:
            rec["save_err"] = str(exc)
        # 保存后重新读取图，确认没有旧引用残留
        exprs2 = expr_graph(mat)
        for e in exprs2:
            for prop in ("material_function", "function_definition"):
                try:
                    v = e.get_editor_property(prop)
                    if v is not None and hasattr(v, "get_path_name"):
                        vp = v.get_path_name()
                        if vp.startswith(OLD_PREFIXES):
                            rec["remaining_old"].append({"node": e.get_name(), "prop": prop, "path": vp})
                except Exception:
                    pass
    except Exception:
        rec["error"] = traceback.format_exc()
        out["errors"].append(traceback.format_exc())
    out["materials"].append(rec)

# ---------- 2. 场景里的元素材质覆盖改指新目录 ----------
def new_elem_for(old_path):
    base = old_path.split("/")[-1].split(".")[0]
    return AMAT_DIR + "/" + base

try:
    world = unreal.EditorLoadingAndSavingUtils.load_map(MAP)
    if world is None:
        out["errors"].append("load_map_failed")
    else:
        for act in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for comp in act.get_components_by_class(unreal.SkeletalMeshComponent):
                try:
                    ov = comp.get_editor_property("override_materials")
                except Exception:
                    continue
                if ov is None or len(ov) == 0:
                    continue
                changed = False
                new_list = []
                for o in ov:
                    if o is None:
                        new_list.append(None)
                        continue
                    op = o.get_path_name().split(".")[0]
                    if op.startswith(OLD_PREFIXES) and "/T08_Baked/Materials/ELEMENT/" in op:
                        np = new_elem_for(op)
                        nm = unreal.load_asset(np)
                        if nm is None:
                            out["map"].setdefault("failed", []).append({"actor": act.get_name(), "old": op, "new": np})
                            new_list.append(o)
                        else:
                            out["map"]["overrides_changed"].append({"actor": act.get_name(), "old": op, "new": nm.get_path_name()})
                            new_list.append(nm)
                            changed = True
                    else:
                        new_list.append(o)
                if changed:
                    try:
                        comp.set_editor_property("override_materials", new_list)
                        out["map"].setdefault("actors", []).append(act.get_name())
                    except Exception:
                        out["errors"].append(traceback.format_exc())
        # 再读一遍确认
        out["map"]["after"] = []
        for act in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for comp in act.get_components_by_class(unreal.SkeletalMeshComponent):
                try:
                    ov = comp.get_editor_property("override_materials")
                except Exception:
                    continue
                if ov and any(o is not None for o in ov):
                    mesh = comp.get_editor_property("skeletal_mesh_asset")
                    out["map"]["after"].append({
                        "actor": act.get_name(),
                        "mesh": mesh.get_path_name() if mesh else None,
                        "overrides": [None if o is None else o.get_path_name() for o in ov],
                    })
        try:
            out["map"]["saved"] = bool(unreal.EditorLoadingAndSavingUtils.save_map(world, MAP))
        except Exception:
            out["errors"].append(traceback.format_exc())
except Exception:
    out["errors"].append(traceback.format_exc())

json.dump(out, open(r"D:/nibs/Saved/NibsT08/relink_amat.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1, default=str)
print("RELINK_AMAT_DONE mats=%d changed_nodes=%d map_changes=%d saved=%s errors=%d" % (
    len(out["materials"]),
    sum(len(m.get("changed", [])) for m in out["materials"]),
    len(out["map"].get("overrides_changed", [])),
    out["map"].get("saved"),
    len(out["errors"])))
