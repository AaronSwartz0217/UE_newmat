import json
import unreal

SRC = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx/ChestMonster_SK"
DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/1359"

VARIANTS = [
    ("ChestMonster_SK_s1", 3, 1, 4, "coverage sampling 4x4 + smooth delta3 radius1"),
    ("ChestMonster_SK_s2", 3, 2, 4, "coverage sampling 4x4 + smooth delta3 radius2"),
    ("ChestMonster_SK_s0", 3, 0, 4, "coverage sampling 4x4 + no post smooth"),
]

eal = unreal.EditorAssetLibrary
out = {"src": SRC, "dst_dir": DST_DIR, "variants": [], "errors": []}

if not eal.does_directory_exist(DST_DIR):
    eal.make_directory(DST_DIR)

for name, edge_delta, radius, subsamples, note in VARIANTS:
    dst = DST_DIR + "/" + name
    rec = {"name": name, "dst": dst, "edge_delta": edge_delta, "radius": radius,
           "coverage": True, "subsamples": subsamples, "note": note}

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
                 ("bake_coverage_sampling", True), ("bake_coverage_subsamples", subsamples),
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

with open(r"D:\nibs\Saved\NibsT08\bake_1359.json", "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=2)
print("BAKE_1359_DONE variants=%d errors=%d" % (len(out["variants"]), len(out["errors"])))
