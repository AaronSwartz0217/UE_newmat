import json

import unreal

SRC = "/Game/NibsFFFFFFFFFFFFFFFFFFF/xxxx"
DST = "/Game/NibsFFFFFFFFFFFFFFFFFFF/yyyy"
NAMES = ["Beholder_SK", "ChestMonster_SK", "FlyingDemon_SK", "SK_BlueSlime",
         "SK_FlameKnight", "SK_LittleDemon", "SK_SkeletonMage1", "SK_StarFish", "WormMonster_SK"]


def hex_to_linear(hex_str):
    h = hex_str.replace("#", "")
    vals = [int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]

    def srgb_to_linear(c):
        return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4

    return [srgb_to_linear(v) for v in vals]


out = []
for name in NAMES:
    mesh = unreal.load_asset(DST + "/" + name)
    rec = {"name": name, "loaded": mesh is not None}
    if mesh is None:
        out.append(rec)
        continue
    mats = []
    for m in mesh.get_editor_property("materials"):
        mi = m.get_editor_property("material_interface")
        slot = str(m.get_editor_property("material_slot_name"))
        entry = {
            "slot": slot,
            "material": mi.get_path_name() if mi else None,
            "parent": None,
            "base_color": None,
        }
        if mi is not None:
            try:
                parent = mi.get_editor_property("parent")
                entry["parent"] = parent.get_path_name() if parent else None
            except Exception:
                pass
            try:
                c = unreal.MaterialEditingLibrary.get_material_instance_vector_parameter_value(mi, "BaseColor")
                entry["base_color"] = [round(c.r, 4), round(c.g, 4), round(c.b, 4), round(c.a, 4)]
            except Exception:
                pass
        # 槽名里的 HEX 与 MI 名字里的 HEX 应一致
        parts = slot.split("_")
        slot_hex = parts[2] if len(parts) > 2 else None
        entry["slot_hex"] = slot_hex
        mats.append(entry)
    rec["slot_count"] = len(mats)
    rec["materials"] = mats

    # MI BaseColor 与槽名 HEX 的一致性
    mismatch = 0
    for e in mats:
        if not e["slot_hex"] or e["base_color"] is None:
            continue
        exp = hex_to_linear(e["slot_hex"])
        got = e["base_color"][:3]
        if max(abs(exp[i] - got[i]) for i in range(3)) > 0.01:
            mismatch += 1
    rec["basecolor_mismatch"] = mismatch

    raw = unreal.NibsT08GeoAuditLibrary.audit_mesh(DST + "/" + name)
    geo = json.loads(raw)
    rd = geo.get("render", {})
    rec["render"] = {
        "vertices": rd.get("vertices"),
        "sections": rd.get("sections"),
        "indices": rd.get("indices"),
        "stats": rd.get("stats"),
    }
    md = geo.get("mesh_description", {})
    rec["md_triangles"] = md.get("triangles")
    rec["md_facets"] = md.get("stats", {}).get("faceted_percent")
    rec["md_mean_angle"] = md.get("stats", {}).get("mean_angle_to_face")

    cmp_raw = unreal.NibsT08GeoAuditLibrary.compare_render_normals(SRC + "/" + name, DST + "/" + name)
    cmp = json.loads(cmp_raw)
    cm = cmp.get("mesh_description", {})
    cr = cmp.get("render", {})
    rec["normal_cmp_md"] = {
        "mean": cm.get("mean_angle_diff"), "max": cm.get("max_angle_diff"),
        "within5": cm.get("samples_within_5deg_percent"), "matched": cm.get("matched"),
        "a": cm.get("a_samples"), "b": cm.get("b_samples"),
    }
    rec["normal_cmp_rd"] = {
        "mean": cr.get("mean_angle_diff"), "max": cr.get("max_angle_diff"),
        "within5": cr.get("samples_within_5deg_percent"), "matched": cr.get("matched"),
        "a": cr.get("a_samples"), "b": cr.get("b_samples"),
    }
    out.append(rec)

with open(r"D:\nibs\Saved\NibsT08\yyyy_verify.json", "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=2)

for r in out:
    if not r.get("loaded"):
        print("FAIL load", r["name"])
        continue
    mats = r["materials"]
    mi_count = sum(1 for m in mats if m["material"] and "MI_Flat_" in m["material"])
    print("%-18s slots=%-3d MI=%-3d bc_mismatch=%d sections=%s md_tris=%s normal_md(mean=%.3f max=%.2f within5=%s) normal_rd(mean=%.2f within5=%s)" % (
        r["name"], r["slot_count"], mi_count, r["basecolor_mismatch"],
        r["render"]["sections"], r["md_triangles"],
        r["normal_cmp_md"]["mean"] or -1, r["normal_cmp_md"]["max"] or -1, r["normal_cmp_md"]["within5"],
        r["normal_cmp_rd"]["mean"] or -1, r["normal_cmp_rd"]["within5"]))
print("YYYY_VERIFY_DONE")
