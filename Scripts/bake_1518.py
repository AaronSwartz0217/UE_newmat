import json, unreal

CFG = json.load(open(r"D:/nibs/Saved/NibsT08/umap_element_skin_config.json", encoding="utf-8"))
COLORS = {}
for r in CFG["rows"]:
    base = r["mesh"].split(".")[0]
    COLORS.setdefault(base, [])
    h = "#" + r["orig_color_hex"].upper()
    if h not in COLORS[base]:
        COLORS[base].append(h)

SRC_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx"
DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/1518最终"
TOL = 8

eal = unreal.EditorAssetLibrary
out = {"src": SRC_DIR, "dst": DST_DIR, "tolerance": TOL, "runs": [], "errors": []}

if not eal.does_directory_exist(DST_DIR):
    ok = eal.make_directory(DST_DIR)
    out["made_directory"] = bool(ok)
out["dir_exists"] = bool(eal.does_directory_exist(DST_DIR))

assets = eal.list_assets(SRC_DIR, recursive=False, include_folder=False)
meshes = []
for a in assets:
    obj = unreal.load_asset(a)
    if obj is not None and obj.get_class().get_name() == "SkeletalMesh":
        meshes.append(a.split(".")[-1])
meshes.sort()
out["meshes"] = meshes

for name in meshes:
    base = name.split(".")[0]
    src = SRC_DIR + "/" + name
    dst = DST_DIR + "/" + name
    rec = {"name": name, "src": src, "dst": dst, "colors": COLORS.get(base, [])}

    if eal.does_asset_exist(dst):
        eal.delete_asset(dst)
    rec["duplicate"] = bool(eal.duplicate_asset(src, dst))
    if not rec["duplicate"]:
        rec["error"] = "duplicate_failed"
        out["errors"].append(rec)
        out["runs"].append(rec)
        continue

    o = unreal.NibsT08BakeOptions()
    for k, v in [("allowed_write_root", DST_DIR), ("apply", True), ("save_assets", True),
                 ("texture_size", 1024), ("padding", 6), ("dual_zone", True),
                 ("special_slot_index", 1),
                 ("effect_slot_name", "T08_Skin"), ("base_slot_name", "T08_Body"),
                 ("effect_zone_colors", COLORS.get(base, [])), ("color_tolerance", TOL),
                 ("chart_max_iterations", 4), ("chart_max_cost", 4.0),
                 ("chart_normal_deviation_weight", 2.0), ("chart_max_area", 0.0),
                 ("brute_force_pack", True), ("block_align_pack", True),
                 ("flatten_faces", True), ("face_flat_area_threshold", 1.5),
                 ("supersample_bake", True), ("bake_supersample_scale", 2),
                 ("generate_mips", True),
                 ("bake_coverage_sampling", True), ("bake_coverage_subsamples", 4),
                 ("bake_smooth_radius", 2), ("bake_smooth_edge_delta", 3)]:
        o.set_editor_property(k, v)

    res = unreal.NibsT08UnwrapLibrary.bake_uv_and_colors(dst, o)
    if isinstance(res, tuple):
        c = [x for x in res if x is not None and not isinstance(x, bool)]
        res = c[-1] if c else None
    if res is None:
        rec["error"] = "result_none"
        out["errors"].append(rec)
        out["runs"].append(rec)
        continue

    rec["skipped"] = int(res.get_editor_property("skipped_count"))
    rec["applied"] = int(res.get_editor_property("applied_count"))
    rec["result_message"] = str(res.get_editor_property("message"))[:600]
    for m in res.get_editor_property("meshes"):
        rec["texture"] = str(m.get_editor_property("texture_path"))
        rec["material"] = str(m.get_editor_property("material_path"))
        rec["effect_faces"] = int(m.get_editor_property("effect_faces"))
        rec["base_faces"] = int(m.get_editor_property("base_faces"))
        rec["effect_colors"] = [str(x) for x in m.get_editor_property("matched_effect_colors")]
        rec["slots"] = [str(x) for x in m.get_editor_property("slot_names")]
        for l in m.get_editor_property("lods"):
            rec["islands"] = int(l.get_editor_property("chart_count"))
            rec["coverage"] = float(l.get_editor_property("uv_area_coverage"))
            rec["match"] = [int(l.get_editor_property("color_match_triangles")),
                            int(l.get_editor_property("color_match_tested"))]
            rec["sections"] = int(l.get_editor_property("section_count_after"))
            rec["warnings"] = str(l.get_editor_property("warnings"))
    out["runs"].append(rec)

with open(r"D:\nibs\Saved\NibsT08\bake_1518.json", "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=2)
print("BAKE_1518_DONE runs=%d errors=%d" % (len(out["runs"]), len(out["errors"])))
