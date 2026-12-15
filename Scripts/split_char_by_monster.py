import unreal, json, traceback

SRC_ROOT = "/Game/AIAsset/Char/1"
OLD_DIR = "/Game/AIAsset/Char/1518最终"
CHAR = "/Game/AIAsset/Char"
MAP = "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/Untitled"

# 网格资产名 -> 怪物名（目录）
MONSTERS = {
    "Beholder_SK": "Beholder",
    "ChestMonster_SK": "ChestMonster",
    "FlyingDemon_SK": "FlyingDemon",
    "SK_BlueSlime": "BlueSlime",
    "SK_FlameKnight": "FlameKnight",
    "SK_LittleDemon": "LittleDemon",
    "SK_SkeletonMage1": "SkeletonMage1",
    "SK_StarFish": "StarFish",
    "WormMonster_SK": "WormMonster",
}

eal = unreal.EditorAssetLibrary
AR = unreal.AssetRegistryHelpers.get_asset_registry()
out = {
    "renamed": [], "failed": [], "deleted_redirectors": [], "delete_failed": [],
    "map_actors": [], "special_actors": [],
    "refs_before": {}, "errors": [], "saved": False,
}

def pkg_of(a):
    return a.split(".")[0]

def do_rename(old_p, new_p):
    try:
        ok = bool(eal.rename_asset(old_p, new_p))
        if ok and eal.does_asset_exist(new_p):
            out["renamed"].append({"old": old_p, "new": new_p})
            return True
        out["failed"].append({"old": old_p, "new": new_p, "ok": ok})
    except Exception as e:
        out["failed"].append({"old": old_p, "new": new_p, "error": str(e)})
        out["errors"].append(traceback.format_exc())
    return False

try:
    AR.scan_paths_synchronous([SRC_ROOT, OLD_DIR, CHAR], True)

    # 记录源资产的外部引用（用于判断除地图外还有谁引用）
    for mesh_name in MONSTERS:
        for old_p in [
            SRC_ROOT + "/" + mesh_name,
            SRC_ROOT + "/Materials/M_T08_Baked_" + mesh_name,
            SRC_ROOT + "/Textures/T_Baked_" + mesh_name,
        ]:
            try:
                refs = AR.get_referencers(old_p, unreal.AssetRegistryDependencyOptions()) or []
                ext = [str(r) for r in refs if str(r) != old_p]
                if ext:
                    out["refs_before"][old_p] = ext
            except Exception:
                out["errors"].append(traceback.format_exc())

    # 按 贴图 -> 材质 -> 网格 顺序迁移
    for mesh_name, mon in MONSTERS.items():
        for sub, prefix, suffix in [
            ("texture", "T_Baked_", mesh_name),
            ("material", "M_T08_Baked_", mesh_name),
            ("mesh", "", mesh_name),
        ]:
            src_sub = {"texture": "Textures", "material": "Materials", "mesh": ""}[sub]
            old_p = SRC_ROOT + ("/" + src_sub if src_sub else "") + "/" + prefix + suffix
            new_p = "%s/%s/%s/%s%s" % (CHAR, mon, sub, prefix, suffix)
            do_rename(old_p, new_p)

    # 清理旧目录里残留的重定向器（Char/1 与 Char/1518最终）
    for d in [SRC_ROOT, OLD_DIR]:
        try:
            AR.scan_paths_synchronous([d], True)
            for a in list(eal.list_assets(d, recursive=True, include_folder=False)):
                p = pkg_of(a)
                try:
                    if bool(eal.delete_asset(p)):
                        out["deleted_redirectors"].append(p)
                    else:
                        out["delete_failed"].append(p)
                except Exception as e:
                    out["delete_failed"].append({"asset": p, "error": str(e)})
            try:
                eal.delete_directory(d)
            except Exception:
                pass
        except Exception:
            out["errors"].append(traceback.format_exc())

    # 修地图引用（网格 + 若覆盖材质也指向旧路径则一并改）
    new_mesh_by_base = {m: "%s/%s/mesh/%s" % (CHAR, mon, m) for m, mon in MONSTERS.items()}
    world = unreal.EditorLoadingAndSavingUtils.load_map(MAP)
    if world is None:
        out["errors"].append("load_map_failed " + MAP)
    else:
        for act in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
            for comp in act.get_components_by_class(unreal.SkeletalMeshComponent):
                mesh = comp.get_editor_property("skeletal_mesh_asset")
                if mesh is None:
                    continue
                p = mesh.get_path_name()
                if "/Char/1/" not in p and "/Char/1518" not in p:
                    continue
                base = p.split("/")[-1].split(".")[0]
                new_p = new_mesh_by_base.get(base)
                if not new_p:
                    out["special_actors"].append({"actor": act.get_name(), "mesh": p, "note": "not_in_list"})
                    continue
                new_mesh = unreal.load_asset(new_p)
                if new_mesh is None:
                    out["errors"].append("load_new_mesh_failed " + new_p)
                    continue
                comp.set_editor_property("skeletal_mesh_asset", new_mesh)
                ovs = [None if o is None else o.get_path_name() for o in comp.get_editor_property("override_materials")]
                out["map_actors"].append({"actor": act.get_name(), "mesh": new_mesh.get_path_name(), "overrides": ovs})
        try:
            out["saved"] = bool(unreal.EditorLoadingAndSavingUtils.save_map(world, MAP))
        except Exception:
            out["errors"].append(traceback.format_exc())
except Exception:
    out["errors"].append(traceback.format_exc())

json.dump(out, open(r"D:/nibs/Saved/NibsT08/split_char_by_monster.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1)
