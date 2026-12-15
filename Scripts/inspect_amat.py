import unreal, json, traceback

AR = unreal.AssetRegistryHelpers.get_asset_registry()
eal = unreal.EditorAssetLibrary
out = {"a_mat_assets": {}, "refs_of_a_mat": {}, "map_overrides": [], "map_mesh_counts": {}, "errors": []}
AR.scan_paths_synchronous(["/Game/A_MaterialShader", "/Game/AIAsset/Char/1518最终", "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF", "/Game/NibsFFFFFFFFFFFFFFFFFFF"], True)

try:
    a_assets = sorted(eal.list_assets("/Game/A_MaterialShader", recursive=True, include_folder=False))
    out["a_mat_assets"] = a_assets
    for a in a_assets:
        pkg = a.split(".")[0]
        deps = [str(x) for x in (AR.get_dependencies(pkg, unreal.AssetRegistryDependencyOptions()) or [])]
        out["a_mat_assets_" + pkg] = deps
        try:
            refs = [str(x) for x in (AR.get_referencers(pkg, unreal.AssetRegistryDependencyOptions()) or [])]
        except Exception:
            refs = []
        out["refs_of_a_mat"][pkg] = {"refs": refs, "deps": deps}
except Exception:
    out["errors"].append(traceback.format_exc())

MAP = "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/Untitled"
world = unreal.EditorLoadingAndSavingUtils.load_map(MAP)
if world is None:
    out["errors"].append("map_load_failed")
else:
    try:
        out["map_assets"] = [str(x) for x in (AR.get_dependencies(MAP, unreal.AssetRegistryDependencyOptions()) or [])]
    except Exception:
        out["errors"].append(traceback.format_exc())
    for act in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        for comp in act.get_components_by_class(unreal.SkeletalMeshComponent):
            mesh = comp.get_editor_property("skeletal_mesh_asset")
            mp = mesh.get_path_name() if mesh else None
            try:
                ov = comp.get_editor_property("override_materials")
                ovp = [None if o is None else o.get_path_name() for o in ov]
            except Exception as e:
                ovp = "ERR:" + str(e)
            out["map_overrides"].append({"actor": act.get_name(), "mesh": mp, "overrides": ovp})

json.dump(out, open(r"D:/nibs/Saved/NibsT08/inspect_amat.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1, default=str)
print("INSPECT_AMAT_DONE a=%d actors=%d" % (len(out["a_mat_assets"]), len(out["map_overrides"])))
