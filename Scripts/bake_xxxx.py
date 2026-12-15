import unreal, json

SRC_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx"
DST_DIR = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxxbaked"

eal = unreal.EditorAssetLibrary
out = {"src": SRC_DIR, "dst": DST_DIR, "runs": [], "errors": []}

if not eal.does_directory_exist(DST_DIR):
    eal.make_directory(DST_DIR)

assets = eal.list_assets(SRC_DIR, recursive=False, include_folder=False)
meshes = []
for a in assets:
    obj = unreal.load_asset(a)
    if obj is not None and obj.get_class().get_name() == "SkeletalMesh":
        meshes.append(a.split(".")[-1])
meshes.sort()
out["meshes"] = meshes

for name in meshes:
    src = SRC_DIR + "/" + name
    dst = DST_DIR + "/" + name
    rec = {"name": name, "src": src, "dst": dst}

    # 先探针拿三角形数，决定贴图尺寸
    probe = unreal.NibsT08BakeOptions()
    probe.set_editor_property("allowed_write_root", DST_DIR)
    probe.set_editor_property("apply", False)
    probe.set_editor_property("dual_zone", True)
    probe.set_editor_property("effect_zone_colors", [])
    probe.set_editor_property("color_tolerance", 20)
    probe_res = unreal.NibsT08UnwrapLibrary.bake_uv_and_colors(src, probe)
    if isinstance(probe_res, tuple):
        c = [x for x in probe_res if x is not None and not isinstance(x, bool)]
        probe_res = c[-1] if c else None

    tris = 0
    if probe_res is not None:
        for m in probe_res.get_editor_property("meshes"):
            for l in m.get_editor_property("lods"):
                tris = max(tris, l.get_editor_property("triangle_count"))
    rec["probe_triangles"] = tris
    size = 1024 if tris <= 3000 else 2048
    pad = 6 if size == 1024 else 8
    rec["texture_size"] = size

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
                 ("texture_size", size), ("padding", pad), ("dual_zone", True),
                 ("effect_zone_colors", []), ("color_tolerance", 20),
                 ("chart_max_iterations", 4), ("chart_max_cost", 4.0),
                 ("chart_normal_deviation_weight", 2.0), ("chart_max_area", 0.0),
                 ("brute_force_pack", True), ("block_align_pack", True),
                 ("flatten_faces", True), ("face_flat_area_threshold", 1.5),
                 ("supersample_bake", True), ("bake_supersample_scale", 2),
                 ("generate_mips", True), ("bake_smooth_radius", 3),
                 ("bake_smooth_edge_delta", 8)]:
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

    for m in res.get_editor_property("meshes"):
        rec["texture"] = m.get_editor_property("texture_path")
        rec["material"] = m.get_editor_property("material_path")
        rec["effect_faces"] = m.get_editor_property("effect_faces")
        rec["base_faces"] = m.get_editor_property("base_faces")
        rec["effect_colors"] = [str(x) for x in m.get_editor_property("matched_effect_colors")]
        rec["slots"] = [str(x) for x in m.get_editor_property("slot_names")]
        for l in m.get_editor_property("lods"):
            rec["islands"] = l.get_editor_property("chart_count")
            rec["coverage"] = l.get_editor_property("uv_area_coverage")
            rec["match"] = [l.get_editor_property("color_match_triangles"),
                            l.get_editor_property("color_match_tested")]
            rec["sections"] = l.get_editor_property("section_count_after")
            rec["warnings"] = str(l.get_editor_property("warnings"))
    out["runs"].append(rec)

with open(r"D:\nibs\Saved\NibsT08\bake_xxxx.json", "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=2)
print("XXXX_BAKE_DONE runs=%d errors=%d" % (len(out["runs"]), len(out["errors"])))
