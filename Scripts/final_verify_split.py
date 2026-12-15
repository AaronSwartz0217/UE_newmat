import unreal, json

CHAR = "/Game/AIAsset/Char"
MAP = "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF/Untitled"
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
EXPECT = {
    "SkeletalMeshActor_26": ("Beholder_SK", "M_Electric_01"),
    "SkeletalMeshActor_27": ("ChestMonster_SK", "M_Mutou_01"),
    "SkeletalMeshActor_28": ("FlyingDemon_SK", "M_Du_01"),
    "SkeletalMeshActor_29": ("SK_BlueSlime", "M_ZuanShi_Red"),
    "SkeletalMeshActor_30": ("SK_FlameKnight", "M_Bing_01"),
    "SkeletalMeshActor_31": ("SK_LittleDemon", "M_Huo_01"),
    "SkeletalMeshActor_32": ("SK_SkeletonMage1", "M_Bing_01"),
    "SkeletalMeshActor_33": ("SK_StarFish", "M_Electric_01"),
    "SkeletalMeshActor_34": ("WormMonster_SK", "M_Du_01"),
    "SkeletalMeshActor_64": ("Beholder_SK", None),
    "SkeletalMeshActor_85": ("ChestMonster_SK", None),
    "SkeletalMeshActor_86": ("FlyingDemon_SK", None),
    "SkeletalMeshActor_87": ("SK_BlueSlime", None),
    "SkeletalMeshActor_88": ("SK_FlameKnight", None),
    "SkeletalMeshActor_89": ("SK_LittleDemon", None),
    "SkeletalMeshActor_90": ("SK_SkeletonMage1", None),
    "SkeletalMeshActor_91": ("SK_StarFish", None),
    "SkeletalMeshActor_92": ("WormMonster_SK", None),
}

eal = unreal.EditorAssetLibrary
AR = unreal.AssetRegistryHelpers.get_asset_registry()
out = {"errors": [], "dirs": {}, "map": {}, "none_count": 0, "ok": True}

AR.scan_paths_synchronous([CHAR, "/Game/LDS--NibsFFFFFFFFFFFFFFFFFFF", "/Game/A_MaterialShader"], True)

for mesh_name, mon in MONSTERS.items():
    mesh_p = "%s/%s/mesh/%s" % (CHAR, mon, mesh_name)
    mat_p = "%s/%s/material/M_T08_Baked_%s" % (CHAR, mon, mesh_name)
    tex_p = "%s/%s/texture/T_Baked_%s" % (CHAR, mon, mesh_name)
    assets = sorted(eal.list_assets("%s/%s" % (CHAR, mon), recursive=True, include_folder=False))
    m = unreal.load_asset(mesh_p)
    deps = [str(x) for x in (AR.get_dependencies(mat_p, unreal.AssetRegistryDependencyOptions()) or [])]
    mat_deps_ok = any(d.startswith(tex_p) for d in deps)
    slots = {}
    if m:
        for s in m.get_editor_property("materials"):
            mi = s.get_editor_property("material_interface")
            slots[str(s.get_editor_property("material_slot_name"))] = None if mi is None else mi.get_path_name()
    out["dirs"][mesh_name] = {
        "monster": mon,
        "count": len(assets),
        "assets": [a.split(".")[0].replace(CHAR + "/", "") for a in assets],
        "tex_dep_ok": mat_deps_ok,
        "slots": slots,
        "bad_deps": [d for d in deps if d.startswith("/Game/") and not d.startswith(CHAR + "/" + mon)],
    }

out["old_dirs"] = {
    d: {"exists": bool(eal.does_directory_exist(d)),
        "assets": list(eal.list_assets(d, recursive=True, include_folder=False))}
    for d in ["/Game/AIAsset/Char/1", "/Game/AIAsset/Char/1518最终"]
}

world = unreal.EditorLoadingAndSavingUtils.load_map(MAP)
actors = {}
for act in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
    for comp in act.get_components_by_class(unreal.SkeletalMeshComponent):
        m = comp.get_editor_property("skeletal_mesh_asset")
        if m is None:
            out["none_count"] += 1
        actors[act.get_name()] = {
            "mesh": None if m is None else m.get_path_name(),
            "overrides": [None if o is None else o.get_path_name() for o in comp.get_editor_property("override_materials")],
        }

bad = []
for aname, (mesh_name, mat_name) in EXPECT.items():
    a = actors.get(aname)
    mon = MONSTERS[mesh_name]
    want_mesh = "%s/%s/mesh/%s" % (CHAR, mon, mesh_name)
    if a is None or a["mesh"] is None or not a["mesh"].startswith(want_mesh):
        bad.append({"actor": aname, "got_mesh": None if a is None else a["mesh"], "want": want_mesh})
        continue
    ovs = a["overrides"]
    if mat_name is None:
        if ovs:
            bad.append({"actor": aname, "overrides": ovs, "want": "none"})
    else:
        if len(ovs) < 2 or ovs[0] is not None or not (ovs[1] or "").endswith(mat_name + "." + mat_name):
            bad.append({"actor": aname, "overrides": ovs, "want": mat_name})

out["map"] = {
    "expected_actors": len(EXPECT),
    "bad": bad,
    "actor_26_34": {str(i): actors.get("SkeletalMeshActor_%d" % i) for i in range(26, 35)},
    "actor_64": actors.get("SkeletalMeshActor_64"),
    "actor_85_92": {str(i): actors.get("SkeletalMeshActor_%d" % i) for i in range(85, 93)},
}
out["ok"] = (
    not bad
    and out["none_count"] == 0
    and all(v["count"] == 3 and v["tex_dep_ok"] and not v["bad_deps"] for v in out["dirs"].values())
    and all(not v["exists"] for v in out["old_dirs"].values())
)

json.dump(out, open(r"D:/nibs/Saved/NibsT08/final_verify_split.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1)
