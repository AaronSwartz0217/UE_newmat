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
DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/_verify1518"
eal = unreal.EditorAssetLibrary
if not eal.does_directory_exist(DST_DIR):
    eal.make_directory(DST_DIR)

out = {"cases": [], "errors": []}
CASES = [("ChestMonster_SK", 1), ("SK_LittleDemon", 0)]
for base, slot in CASES:
    name = base + "." + base
    src = SRC_DIR + "/" + name
    dst = DST_DIR + "/" + name
    rec = {"name": base, "special_slot_index": slot, "colors": COLORS.get(base, [])}
    if eal.does_asset_exist(dst):
        eal.delete_asset(dst)
    rec["duplicate"] = bool(eal.duplicate_asset(src, dst))
    o = unreal.NibsT08BakeOptions()
    for k, v in [("allowed_write_root", DST_DIR), ("apply", True), ("save_assets", True),
                 ("texture_size", 1024), ("padding", 6), ("dual_zone", True),
                 ("special_slot_index", slot),
                 ("effect_slot_name", "T08_Skin"), ("base_slot_name", "T08_Body"),
                 ("effect_zone_colors", COLORS.get(base, [])), ("color_tolerance", 8),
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
        rec["error"] = "result_none"; out["errors"].append(base); out["cases"].append(rec); continue
    rec["message"] = str(res.get_editor_property("message"))[:500]
    for m in res.get_editor_property("meshes"):
        rec["slots"] = [str(x) for x in m.get_editor_property("slot_names")]
        rec["effect_faces"] = int(m.get_editor_property("effect_faces"))
        rec["base_faces"] = int(m.get_editor_property("base_faces"))
        for l in m.get_editor_property("lods"):
            rec["warnings"] = str(l.get_editor_property("warnings"))
            rec["sections"] = int(l.get_editor_property("section_count_after"))
    out["cases"].append(rec)

json.dump(out, open(r"D:/nibs/Saved/NibsT08/verify_slot_mapping_1518.json", "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print("VERIFY_SLOT_DONE cases=%d errors=%d" % (len(out["cases"]), len(out["errors"])))
