import json
import os

import unreal

DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/yyyy"
SRC_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx"
ALLOWED_ROOTS = ["/Game/RPGMonsterWave2PBR", "/Game/NibsFFFFFFFFFFFFFFFFFFF"]
GENERATED_ROOT = "/Game/RPGMonsterWave2PBR/NibsT08/Generated"


def unwrap(value):
    if isinstance(value, tuple):
        cands = [x for x in value if x is not None and not isinstance(x, bool)]
        return cands[-1] if cands else None
    return value


def gp(obj, names, default=None):
    if isinstance(names, str):
        names = (names,)
    for n in names:
        try:
            return obj.get_editor_property(n)
        except Exception:
            continue
    return default


def set_prop(obj, names, value):
    for name in names:
        try:
            obj.set_editor_property(name, value)
            return name
        except Exception:
            continue
    return None


def dump_result(result):
    data = {
        "message": str(gp(result, "message")),
        "mesh_count": gp(result, "mesh_count"),
        "skipped_count": gp(result, "skipped_count"),
        "modified_count": gp(result, "modified_count"),
        "total_slot_count": gp(result, "total_slot_count"),
        "sandbox_root": str(gp(result, "sandbox_root")),
        "json_path": str(gp(result, "json_path")),
        "meshes": [],
    }
    for mesh in gp(result, "meshes"):
        m = {
            "asset_path": str(gp(mesh, "asset_path")),
            "asset_name": str(gp(mesh, "asset_name")),
            "slot_count_before": gp(mesh, "slot_count_before"),
            "slot_count_after": gp(mesh, "slot_count_after"),
            "color_count": gp(mesh, "color_count"),
            "slot_names": [str(x) for x in gp(mesh, "slot_names")],
            "slot_materials": [str(x) for x in gp(mesh, "slot_materials")],
            "modified": bool(gp(mesh, "modified")),
            "saved": bool(gp(mesh, "saved")),
            "message": str(gp(mesh, "message")),
            "lods": [],
        }
        for lod in gp(mesh, "lods"):
            groups = []
            for g in gp(lod, "groups"):
                groups.append({
                    "slot_name": str(gp(g, "slot_name")),
                    "hex": str(gp(g, "color_hex")),
                    "faces": gp(g, "face_count"),
                    "semantic": str(gp(g, "semantic")),
                    "excluded": bool(gp(g, "excluded_color")),
                })
            m["lods"].append({
                "lod_index": gp(lod, "lod_index"),
                "uv_source": str(gp(lod, "uv_source")),
                "triangle_count": gp(lod, "triangle_count"),
                "polygon_count": gp(lod, "polygon_count"),
                "section_before": gp(lod, "section_count_before"),
                "section_after": gp(lod, "section_count_after"),
                "committed": bool(gp(lod, "committed")),
                "original_vertex_count": gp(lod, "original_vertex_count"),
                "rebuilt_vertex_count": gp(lod, "rebuilt_vertex_count"),
                "tangent_match_ratio": gp(lod, "tangent_match_ratio"),
                "warnings": str(gp(lod, "warnings")),
                "groups": groups,
            })
        data["meshes"].append(m)
    return data


def load_prepare_paths():
    with open(r"D:\nibs\Saved\NibsT08\yyyy_prepare.json", encoding="utf-8") as f:
        prep = json.load(f)
    paths = []
    for rec in prep["meshes"]:
        name = rec["name"]
        paths.append(DST_DIR + "/" + name + "." + name)
    return paths, prep


def dir_mtimes(root_dir):
    base = os.path.join(unreal.Paths.project_content_dir(), root_dir[len("/Game/"):])
    result = {}
    for fn in sorted(os.listdir(base)):
        p = os.path.join(base, fn)
        result[fn] = os.path.getmtime(p)
    return result


def build_options(apply_flag):
    opt = unreal.NibsT08ApplyOptions()
    set_prop(opt, ("allowed_roots",), ALLOWED_ROOTS)
    set_prop(opt, ("generated_root",), GENERATED_ROOT)
    set_prop(opt, ("sandbox_root",), DST_DIR)
    set_prop(opt, ("apply", "b_apply", "bApply"), apply_flag)
    set_prop(opt, ("save_assets", "b_save_assets", "bSaveAssets"), True)
    set_prop(opt, ("write_csv", "b_write_csv", "bWriteCsv"), True)
    set_prop(opt, ("max_slots",), 32)
    set_prop(opt, ("dual_zone", "b_dual_zone", "bDualZone"), False)
    return opt


out = {"dst": DST_DIR, "probe": None, "apply": None, "errors": []}
paths, prep = load_prepare_paths()
out["paths"] = paths

src_before = dir_mtimes(SRC_DIR)

# 1) 探测
probe_raw = unreal.NibsT08ApplyLibrary.apply_slot_rebuild(paths, build_options(False))
probe = unwrap(probe_raw)
if probe is None:
    out["errors"].append("probe_result_none")
else:
    out["probe"] = dump_result(probe)
    unreal.log("[NibsYyyy] PROBE %s" % out["probe"]["message"].replace("\n", " | "))

# 2) 真正应用（探测成功才应用）
if out["probe"] is not None and out["probe"]["skipped_count"] == 0:
    apply_raw = unreal.NibsT08ApplyLibrary.apply_slot_rebuild(paths, build_options(True))
    applied = unwrap(apply_raw)
    if applied is None:
        out["errors"].append("apply_result_none")
    else:
        out["apply"] = dump_result(applied)
        unreal.log("[NibsYyyy] APPLY %s" % out["apply"]["message"].replace("\n", " | "))
else:
    out["errors"].append("probe_had_skips")

src_after = dir_mtimes(SRC_DIR)
out["src_unchanged"] = all(src_before.get(k) == src_after.get(k) for k in src_before)

# 3) 校验保存后的资产：槽/材质/贴图实际状态
verify = []
for name in [p.split("/")[-1].split(".")[0] for p in paths]:
    asset_path = DST_DIR + "/" + name
    mesh = unreal.load_asset(asset_path)
    if mesh is None:
        verify.append({"name": name, "loaded": False})
        continue
    mats = []
    for m in mesh.get_editor_property("materials"):
        mi = m.get_editor_property("material_interface")
        slot_name = str(m.get_editor_property("material_slot_name"))
        mats.append({
            "slot": slot_name,
            "material": mi.get_path_name() if mi else None,
            "class": mi.get_class().get_name() if mi else None,
        })
    # 渲染数据里的 section 数
    sec_count = None
    try:
        sec_count = mesh.get_resource_for_rendering().get_editor_property("lod_render_data")[0].get_editor_property("render_sections").__len__()
    except Exception:
        sec_count = None
    verify.append({
        "name": name,
        "loaded": True,
        "slot_count": len(mats),
        "materials": mats,
        "render_sections": sec_count,
    })
out["verify"] = verify

with open(r"D:\nibs\Saved\NibsT08\yyyy_apply.json", "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=2)

print("YYYY_APPLY_DONE probe_skips=%s apply=%s errors=%s" % (
    out["probe"]["skipped_count"] if out["probe"] else None,
    out["apply"] is not None, out["errors"]))
