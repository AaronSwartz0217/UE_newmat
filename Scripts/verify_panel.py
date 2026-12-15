import unreal
o = unreal.NibsT08BakeOptions()
o.set_editor_property("bake_coverage_sampling", True)
o.set_editor_property("bake_coverage_subsamples", 4)
print("PANEL_OPTS_OK", o.get_editor_property("bake_coverage_sampling"), o.get_editor_property("bake_coverage_subsamples"))
