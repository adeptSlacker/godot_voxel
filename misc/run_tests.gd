extends SceneTree

# Usage: godot --headless -s run_tests.gd -- [--include=name,name] [--gpu]
# Tests run on the first frame, because terrain tests need the root to be inside the tree, which it is not yet in
# _init() or _initialize().
func _process(_delta):
	var options := {}
	var excludes := []
	for a in OS.get_cmdline_user_args():
		if a.begins_with("--include="):
			options["includes"] = Array(a.substr(10).split(","))
	if not OS.get_cmdline_user_args().has("--gpu"):
		excludes.append("test_normalmap_render_gpu")
	options["excludes"] = excludes
	VoxelEngine.run_tests(options)
	return true
