import json
import os

import unreal

SRC_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx"
DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/yyyy"
ALLOWED_ROOTS = ["/Game/RPGMonsterWave2PBR", "/Game/NibsFFFFFFFFFFFFFFFFFFF"]
GENERATED_ROOT = "/Game/RPGMonsterWave2PBR/NibsT08/Generated"

eal = unreal.EditorAssetLibrary


def unwrap(value):
    if isinstance(value, tuple):
        cands = [x for x in value if x is not None and not isinstance(x, bool)]
        return cands[-1] if cands else None
    return value


def set_prop(obj, names, value):
    for name in names:
        try:
            obj.set_editor_property(name, value)
            return name
        except Exception:
            continue
    return None


out = {"src": SRC_DIR, "dst": DST_DIR, "generated_root": GENERATED_ROOT, "meshes": [], "errors": []}

# 1) 列出源目录骨骼网格
assets = eal.list_assets(SRC_DIR, recursive=False, include_folder=False)
names = []
for a in assets:
    obj = unreal.load_asset(a)
    if obj is not None and obj.get_class().get_name() == "SkeletalMesh":
        names.append(a.split(".")[-1])
names.sort()
out["src_meshes"] = names

if not eal.does_directory_exist(DST_DIR):
    eal.make_directory(DST_DIR)

# 2) 复制到 yyyy（已存在则保留，不覆盖）
dst_paths = []
for name in names:
    src = SRC_DIR + "/" + name
    dst = DST_DIR + "/" + name
    rec = {"name": name, "src": src, "dst": dst}
    if eal.does_asset_exist(dst):
        rec["duplicated"] = False
        rec["note"] = "already_exists"
    else:
        ok = bool(eal.duplicate_asset(src, dst))
        rec["duplicated"] = ok
        if ok:
            eal.save_asset(dst)
        else:
            out["errors"].append({"stage": "duplicate", "name": name})
    dst_paths.append(dst + "." + name)
    out["meshes"].append(rec)

# 3) 给 yyyy 的网格建颜色表（按新路径落盘，不覆盖 xxxx 的表）
audit_opts = unreal.NibsT08AuditOptions()
ct_res = unwrap(unreal.NibsT08ColorTableLibrary.build_color_tables(dst_paths, audit_opts))
if ct_res is not None:
    out["color_table"] = {
        "table_count": ct_res.get_editor_property("table_count"),
        "total_color_count": ct_res.get_editor_property("total_color_count"),
        "skipped_count": ct_res.get_editor_property("skipped_count"),
        "message": str(ct_res.get_editor_property("message")),
        "tables": [],
    }
    for t in ct_res.get_editor_property("tables"):
        entry = {
            "asset": str(t.get_editor_property("asset_path")),
            "color_count": t.get_editor_property("color_count"),
            "palette": str(t.get_editor_property("palette_texture")),
            "colors": [],
        }
        for c in t.get_editor_property("colors"):
            entry["colors"].append(str(c.get_editor_property("hex")))
        out["color_table"]["tables"].append(entry)
else:
    out["errors"].append({"stage": "color_table", "note": "result_none"})

# 4) 生成纯色材质（复用/补齐 Generated 目录下的 MI_Flat_HEX）
mat_opts = unreal.NibsT08MaterialOptions()
set_prop(mat_opts, ("allowed_roots",), ALLOWED_ROOTS)
set_prop(mat_opts, ("generated_root",), GENERATED_ROOT)
set_prop(mat_opts, ("create_assets", "b_create_assets", "bCreateAssets"), True)
set_prop(mat_opts, ("write_csv", "b_write_csv"), True)

plan = unwrap(unreal.NibsT08MaterialLibrary.build_material_plan(dst_paths, mat_opts))
if plan is not None:
    out["plan"] = {
        "asset_count": plan.get_editor_property("asset_count"),
        "variant_count": plan.get_editor_property("variant_count"),
        "color_count": plan.get_editor_property("color_count"),
        "generated_root": str(plan.get_editor_property("generated_root")),
        "message": str(plan.get_editor_property("message")),
        "variants": [],
        "entries": [],
    }
    for v in plan.get_editor_property("variants"):
        out["plan"]["variants"].append({
            "key": str(v.get_editor_property("variant_key")),
            "parent": str(v.get_editor_property("parent_material_path")),
            "blend": str(v.get_editor_property("blend_mode")),
            "two_sided": bool(v.get_editor_property("two_sided")),
            "existed": bool(v.get_editor_property("existed")),
        })
    created = unwrap(unreal.NibsT08MaterialLibrary.create_materials(mat_opts, plan))
    if created is not None:
        created_entries = 0
        existed_entries = 0
        missing_entries = 0
        for e in created.get_editor_property("entries"):
            mp = str(e.get_editor_property("material_path"))
            b_created = bool(e.get_editor_property("created"))
            b_existed = bool(e.get_editor_property("existed"))
            if b_created:
                created_entries += 1
            if b_existed:
                existed_entries += 1
            if not eal.does_asset_exist(mp):
                missing_entries += 1
            out["plan"]["entries"].append({
                "hex": str(e.get_editor_property("color_hex")),
                "path": mp,
                "created": b_created,
                "existed": b_existed,
            })
        out["material_created"] = {
            "message": str(created.get_editor_property("message")),
            "created": created_entries,
            "existed": existed_entries,
            "missing": missing_entries,
            "total": len(out["plan"]["entries"]),
        }
    else:
        out["errors"].append({"stage": "create_materials", "note": "result_none"})
else:
    out["errors"].append({"stage": "material_plan", "note": "result_none"})

with open(r"D:\nibs\Saved\NibsT08\yyyy_prepare.json", "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=2)

unreal.log("[NibsYyyy] PREPARE_DONE meshes=%d errors=%d" % (len(out["meshes"]), len(out["errors"])))
print("YYYY_PREPARE_DONE meshes=%d errors=%d" % (len(out["meshes"]), len(out["errors"])))
