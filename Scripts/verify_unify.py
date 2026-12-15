import unreal, json, traceback

AR = unreal.AssetRegistryHelpers.get_asset_registry()
eal = unreal.EditorAssetLibrary
OUT = r"D:/nibs/Saved/NibsT08/verify_unify.json"
MAP = "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/Untitled"
OLD_ELEM = "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/T08_Baked/Materials/ELEMENT/"
NEW_ELEM = "/Game/A_MaterialShader/ELEMENT/"
NEW_UV = "/Game/A_MaterialShader/UV/"
CHAR = "/Game/AIAsset/Char/1518最终"

res = {"errors": [], "amat": {}, "old_elem_referencers": {}, "map": {}, "char": {}}

def deps_of(pkg):
    try:
        return sorted(str(x) for x in (AR.get_dependencies(pkg, unreal.AssetRegistryDependencyOptions()) or []))
    except Exception:
        return ["ERR:" + traceback.format_exc().replace("\n", " ")]

def refs_of(pkg):
    try:
        return sorted(str(x) for x in (AR.get_referencers(pkg, unreal.AssetRegistryDependencyOptions()) or []))
    except Exception:
        return ["ERR:" + traceback.format_exc().replace("\n", " ")]

try:
    AR.scan_paths_synchronous(["/Game/A_MaterialShader", "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF", CHAR], True)

    # 1. A_MaterialShader 资产与依赖
    amat = sorted(eal.list_assets("/Game/A_MaterialShader", recursive=True, include_folder=False))
    res["amat"]["count"] = len(amat)
    for a in amat:
        pkg = a.split(".")[0]
        d = deps_of(pkg)
        res["amat"][pkg] = {
            "deps": d,
            "old_deps": [x for x in d if x.startswith("/Game/LDS--") or x.startswith("/Game/Nibs")],
        }

    # 2. 旧 ELEMENT 目录资产的引用者
    old = sorted(eal.list_assets("/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/T08_Baked/Materials/ELEMENT", recursive=False, include_folder=False))
    res["old_elem_referencers"]["count"] = len(old)
    for a in old:
        pkg = a.split(".")[0]
        rf = refs_of(pkg)
        res["old_elem_referencers"][pkg] = rf

    # 3. 地图覆盖与路径
    world = unreal.EditorLoadingAndSavingUtils.load_map(MAP)
    if world is None:
        res["errors"].append("load_map_failed")
    else:
        ovs = []
        bad = 0
        for act in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for comp in act.get_components_by_class(unreal.SkeletalMeshComponent):
                try:
                    ov = comp.get_editor_property("override_materials")
                except Exception:
                    continue
                if ov and any(o is not None for o in ov):
                    mesh = comp.get_editor_property("skeletal_mesh_asset")
                    paths = [None if o is None else o.get_path_name() for o in ov]
                    ovs.append({"actor": act.get_name(), "mesh": mesh.get_path_name() if mesh else None, "overrides": paths})
                    for p in paths:
                        if p and not p.startswith(NEW_ELEM):
                            bad += 1
        res["map"] = {"override_actors": len(ovs), "non_new_overrides": bad, "actors": ovs}
        try:
            mdeps = deps_of(MAP)
            res["map"]["deps_old_elem"] = [x for x in mdeps if x.startswith(OLD_ELEM)]
            res["map"]["deps_new_elem"] = [x for x in mdeps if x.startswith(NEW_ELEM)]
        except Exception:
            res["errors"].append(traceback.format_exc())

    # 4. 1518最终 资产依赖
    chars = sorted(eal.list_assets(CHAR, recursive=True, include_folder=False))
    res["char"]["count"] = len(chars)
    for a in chars:
        pkg = a.split(".")[0]
        d = deps_of(pkg)
        res["char"][pkg] = {"deps": d, "old_deps": [x for x in d if "/T08_Baked/" in x or "/NibsT08" in x]}

except Exception:
    res["errors"].append(traceback.format_exc())

json.dump(res, open(OUT, "w", encoding="utf-8"), ensure_ascii=False, indent=1, default=str)
print("VERIFY_UNIFY_DONE amat=%d old=%d map_actors=%d char=%d errors=%d" % (
    res["amat"].get("count", 0), res["old_elem_referencers"].get("count", 0),
    res["map"].get("override_actors", 0), res["char"].get("count", 0), len(res["errors"])))
