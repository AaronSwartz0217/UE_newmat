import json
import unreal

SRC = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx/ChestMonster_SK"
DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/z"

# 变体：对照 = 当前线上参数（delta 8 / radius 3）；A/C/B 为候选
VARIANTS = [
    ("ChestMonster_SK_d8r3", 8, 3, "control: 与 xxxxbaked 当前参数一致"),
    ("ChestMonster_SK_d3r3", 3, 3, "A: 降低种子阈值，化开相近色硬线"),
    ("ChestMonster_SK_d4r4", 4, 4, "C: 折中，防压缩噪点误判"),
    ("ChestMonster_SK_d3r5", 3, 5, "B: 更柔，观察是否过糊"),
]

eal = unreal.EditorAssetLibrary
out = {"src": SRC, "dst_dir": DST_DIR, "variants": [], "errors": []}

if not eal.does_directory_exist(DST_DIR):
    eal.make_directory(DST_DIR)

for name, edge_delta, radius, note in VARIANTS:
    dst = DST_DIR + "/" + name
    rec = {"name": name, "dst": dst, "edge_delta": edge_delta, "radius": radius, "note": note}

    if eal.does_asset_exist(dst):
        eal.delete_asset(dst)
    rec["duplicate"] = bool(eal.duplicate_asset(SRC, dst))
    if not rec["duplicate"]:
        rec["error"] = "duplicate_failed"
        out["errors"].append(rec)
        out["variants"].append(rec)
        continue

    o = unreal.NibsT08BakeOptions()
    for k, v in [("allowed_write_root", DST_DIR), ("apply", True), ("save_assets", True),
                 ("texture_size", 1024), ("padding", 6), ("dual_zone", True),
                 ("effect_zone_colors", []), ("color_tolerance", 20),
                 ("chart_max_iterations", 4), ("chart_max_cost", 4.0),
                 ("chart_normal_deviation_weight", 2.0), ("chart_max_area", 0.0),
                 ("brute_force_pack", True), ("block_align_pack", True),
                 ("flatten_faces", True), ("face_flat_area_threshold", 1.5),
                 ("supersample_bake", True), ("bake_supersample_scale", 2),
                 ("generate_mips", True),
                 ("bake_smooth_radius", radius), ("bake_smooth_edge_delta", edge_delta)]:
        o.set_editor_property(k, v)

    res = unreal.NibsT08UnwrapLibrary.bake_uv_and_colors(dst, o)
    if isinstance(res, tuple):
        c = [x for x in res if x is not None and not isinstance(x, bool)]
        res = c[-1] if c else None
    if res is None:
        rec["error"] = "result_none"
        out["errors"].append(rec)
        out["variants"].append(rec)
        continue

    for m in res.get_editor_property("meshes"):
        rec["texture"] = str(m.get_editor_property("texture_path"))
        rec["material"] = str(m.get_editor_property("material_path"))
        rec["slots"] = [str(x) for x in m.get_editor_property("slot_names")]
        for l in m.get_editor_property("lods"):
            rec["islands"] = l.get_editor_property("chart_count")
            rec["coverage"] = l.get_editor_property("uv_area_coverage")
            rec["match"] = [l.get_editor_property("color_match_triangles"),
                            l.get_editor_property("color_match_tested")]
            rec["sections"] = l.get_editor_property("section_count_after")
            rec["warnings"] = str(l.get_editor_property("warnings"))
    out["variants"].append(rec)

with open(r"D:\nibs\Saved\NibsT08\bake_z_chest.json", "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=2)
print("Z_CHEST_DONE variants=%d errors=%d" % (len(out["variants"]), len(out["errors"])))
