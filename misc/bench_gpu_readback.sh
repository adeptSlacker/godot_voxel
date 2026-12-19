#!/usr/bin/env bash
# Measures how long GPU detail-texture results take to come back to the CPU, with blocking readback (before the
# async readback change) and with async readback (current code), on the GPU of the machine running it.
#
# It builds the Godot editor with this module and its tests twice: once from VOXEL_REF, and once from VOXEL_REF with
# the async readback merge reverted (tests kept, so both builds run the same benchmark). Then it runs
# `bench_gpu_detail_texture_readback` with each build, alternating, and prints the timings.
#
# Usage:
#   misc/bench_gpu_readback.sh [work_dir]          (default work_dir: ~/voxel-gpu-bench)
#
# Environment variables (all optional):
#   GODOT_DIR    Existing Godot 4.8 source tree to build in. Default: clones 4.8-stable into work_dir/godot.
#                Its modules/voxel is replaced with a symlink to work_dir/voxel (on Windows, with the module clone itself).
#   VOXEL_REPO   Module repository. Default: https://github.com/adeptSlacker/godot_voxel.git
#   VOXEL_REF    Branch or commit to benchmark. Default: master
#   C1_MERGE     Merge commit of the async readback change to revert for the "before" build. Default: d270fc3
#   JOBS         Parallel build jobs. Default: number of CPU cores.
#   RUNS         Benchmark runs per build. Default: 3
#   SCONS_ARGS   Extra SCons arguments.
#   GODOT_ARGS   Extra arguments for the Godot binary, such as "--rendering-driver d3d12" or "--gpu-index 1".
#
# Needs: git, python3 with scons (pip install scons), a C++ toolchain that can build Godot, and a GPU driver with
# Vulkan (or the platform's default RenderingDevice driver). On Windows, run it from Git Bash.

set -euo pipefail

WORK_DIR="${1:-$HOME/voxel-gpu-bench}"
VOXEL_REPO="${VOXEL_REPO:-https://github.com/adeptSlacker/godot_voxel.git}"
VOXEL_REF="${VOXEL_REF:-master}"
C1_MERGE="${C1_MERGE:-d270fc3}"
RUNS="${RUNS:-3}"
SCONS_ARGS="${SCONS_ARGS:-}"
GODOT_ARGS="${GODOT_ARGS:-}"

if [[ -z "${JOBS:-}" ]]; then
	JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"
fi

case "$(uname -s)" in
	Linux*) PLATFORM=linuxbsd; SCONS_PLATFORM_ARGS="accesskit=no" ;;
	Darwin*) PLATFORM=macos; SCONS_PLATFORM_ARGS="" ;;
	# The benchmark uses Vulkan, so skip the Direct3D 12 and ANGLE SDKs that Godot otherwise requires
	MINGW* | MSYS* | CYGWIN*) PLATFORM=windows; SCONS_PLATFORM_ARGS="d3d12=no angle=no accesskit=no" ;;
	*) echo "Unsupported OS: $(uname -s)" >&2; exit 1 ;;
esac

# On Windows, `python3` can be the Microsoft Store placeholder, so prefer one that actually runs
PYTHON=python3
if ! python3 -c "" >/dev/null 2>&1; then
	PYTHON=python
fi

if command -v scons >/dev/null 2>&1; then
	SCONS=(scons)
else
	SCONS=("$PYTHON" -m SCons)
fi

mkdir -p "$WORK_DIR"
WORK_DIR="$(cd "$WORK_DIR" && pwd)"
LOG_DIR="$WORK_DIR/logs"
mkdir -p "$LOG_DIR"

log() {
	echo "[bench] $*"
}

# --- Sources ---

if [[ -z "${GODOT_DIR:-}" ]]; then
	GODOT_DIR="$WORK_DIR/godot"
	if [[ ! -d "$GODOT_DIR/.git" ]]; then
		log "Cloning Godot 4.8-stable"
		git clone --depth 1 --branch 4.8-stable https://github.com/godotengine/godot.git "$GODOT_DIR"
	fi
fi
GODOT_DIR="$(cd "$GODOT_DIR" && pwd)"

if [[ "$PLATFORM" == windows ]]; then
	# Git Bash's `ln -s` copies instead of linking, which would make both builds use the same code. Keep the module
	# clone inside Godot instead.
	VOXEL_DIR="$GODOT_DIR/modules/voxel"
	if [[ -e "$VOXEL_DIR" && ! -d "$VOXEL_DIR/.git" ]]; then
		rm -rf "$VOXEL_DIR"
	fi
else
	VOXEL_DIR="$WORK_DIR/voxel"
	rm -rf "$GODOT_DIR/modules/voxel"
	ln -s "$VOXEL_DIR" "$GODOT_DIR/modules/voxel"
fi

if [[ ! -d "$VOXEL_DIR/.git" ]]; then
	log "Cloning $VOXEL_REPO"
	git clone "$VOXEL_REPO" "$VOXEL_DIR"
fi
git -C "$VOXEL_DIR" fetch origin "$VOXEL_REF" 2>/dev/null || true
git -C "$VOXEL_DIR" reset --hard -q
git -C "$VOXEL_DIR" checkout -q --detach "origin/$VOXEL_REF" 2>/dev/null || git -C "$VOXEL_DIR" checkout -q --detach "$VOXEL_REF"
VOXEL_COMMIT="$(git -C "$VOXEL_DIR" rev-parse --short HEAD)"

if ! git -C "$VOXEL_DIR" grep -q bench_gpu_detail_texture_readback HEAD -- tests/tests.cpp; then
	echo "$VOXEL_REF ($VOXEL_COMMIT) has no bench_gpu_detail_texture_readback test." >&2
	exit 1
fi

# --- Builds ---

find_editor_binary() {
	# Newest editor binary. On Windows, prefer the console wrapper so output reaches the terminal.
	local pattern="godot.$PLATFORM.editor.*"
	if [[ "$PLATFORM" == windows ]]; then
		pattern="godot.$PLATFORM.editor.*.console.exe"
	fi
	ls -t "$GODOT_DIR"/bin/$pattern 2>/dev/null | grep -v -E '\.(pdb|exp|lib)$' | head -n 1
}

build() {
	local name="$1"
	log "Building '$name' with $JOBS jobs (log: $LOG_DIR/build-$name.log)"
	(
		cd "$GODOT_DIR"
		# shellcheck disable=SC2086
		"${SCONS[@]}" platform=$PLATFORM target=editor voxel_tests=yes -j"$JOBS" $SCONS_PLATFORM_ARGS $SCONS_ARGS
	) >"$LOG_DIR/build-$name.log" 2>&1 || {
		tail -n 40 "$LOG_DIR/build-$name.log"
		echo "Build '$name' failed, see $LOG_DIR/build-$name.log" >&2
		exit 1
	}
	local bin
	bin="$(find_editor_binary)"
	if [[ -z "$bin" ]]; then
		echo "Could not find the built editor binary in $GODOT_DIR/bin" >&2
		exit 1
	fi
	local ext=""
	[[ "$PLATFORM" == windows ]] && ext=".exe"
	# On Windows the console wrapper launches the GUI binary next to it, so copy both.
	if [[ "$PLATFORM" == windows ]]; then
		cp "${bin%.console.exe}.exe" "$WORK_DIR/godot-$name-gui.exe"
		# The wrapper looks for <its name without .console>.exe
		cp "$bin" "$WORK_DIR/godot-$name-gui.console.exe"
		echo "$WORK_DIR/godot-$name-gui.console.exe" >"$WORK_DIR/godot-$name.path"
	else
		cp "$bin" "$WORK_DIR/godot-$name$ext"
		echo "$WORK_DIR/godot-$name$ext" >"$WORK_DIR/godot-$name.path"
	fi
}

build after

log "Reverting the async readback merge $C1_MERGE for the 'before' build"
git -C "$VOXEL_DIR" revert --no-commit -m 1 "$C1_MERGE"
# Keep the current tests, so both builds run the same benchmark
git -C "$VOXEL_DIR" checkout HEAD -- tests/
build before
git -C "$VOXEL_DIR" reset --hard -q

# --- Benchmark project ---

PROJECT_DIR="$WORK_DIR/project"
mkdir -p "$PROJECT_DIR"
cat >"$PROJECT_DIR/project.godot" <<'EOF'
config_version=5

[application]

config/name="Voxel GPU readback benchmark"

[display]

window/size/viewport_width=320
window/size/viewport_height=180
EOF
cat >"$PROJECT_DIR/run_bench.gd" <<'EOF'
extends SceneTree

# Runs on the first frame, once the rendering device exists.
func _process(_delta):
	print("BENCH adapter=", RenderingServer.get_video_adapter_vendor(), " / ", RenderingServer.get_video_adapter_name(),
		" / ", RenderingServer.get_video_adapter_api_version())
	VoxelEngine.run_tests({ "includes": ["bench_gpu_detail_texture_readback"] })
	return true
EOF

# Import once so later runs don't spend time on it
"$(cat "$WORK_DIR/godot-after.path")" --path "$PROJECT_DIR" --headless --import >/dev/null 2>&1 || true

# --- Runs ---

RESULTS="$WORK_DIR/results.txt"
: >"$RESULTS"

for ((i = 1; i <= RUNS; ++i)); do
	for name in before after; do
		bin="$(cat "$WORK_DIR/godot-$name.path")"
		out="$LOG_DIR/run-$name-$i.log"
		log "Run $i/$RUNS: $name"
		# Not headless: the headless display server has no rendering device.
		# shellcheck disable=SC2086
		"$bin" --path "$PROJECT_DIR" -s run_bench.gd $GODOT_ARGS >"$out" 2>&1 || true
		summary="$(grep -m1 'BENCH gpu_readback summary' "$out" || true)"
		if [[ -z "$summary" ]]; then
			tail -n 30 "$out"
			echo "No benchmark result in $out (is a GPU with RenderingDevice support available?)" >&2
			exit 1
		fi
		echo "$name $i $summary" >>"$RESULTS"
	done
done

ADAPTER="$(grep -m1 'BENCH adapter=' "$LOG_DIR/run-after-1.log" | sed 's/^BENCH adapter=//')"

"$PYTHON" - "$RESULTS" "$VOXEL_COMMIT" "$C1_MERGE" "$ADAPTER" <<'EOF'
import re, sys, statistics
path, commit, c1, adapter = sys.argv[1:5]
runs = {"before": [], "after": []}
for line in open(path):
    name = line.split()[0]
    fields = dict(re.findall(r"(\w+)=([\d.]+)", line))
    runs[name].append(fields)
print()
print(f"GPU: {adapter}")
print(f"Module: {commit} (after) vs {commit} with {c1} reverted (before)")
print(f"Each run: {runs['after'][0]['tasks']} detail-texture tasks per round, {runs['after'][0]['rounds']} timed rounds")
print()
print(f"{'build':<8}{'median ms per round (each run)':<44}{'overall median':>15}")
med = {}
for name in ("before", "after"):
    meds = [float(r["median_ms"]) for r in runs[name]]
    med[name] = statistics.median(meds)
    print(f"{name:<8}{', '.join(f'{m:.1f}' for m in meds):<44}{med[name]:>15.1f}")
print()
change = (med["before"] - med["after"]) / med["before"] * 100.0
word = "faster" if change >= 0 else "slower"
print(f"Async readback is {abs(change):.1f}% {word} ({med['before']:.1f} ms -> {med['after']:.1f} ms per round)")
EOF

log "Raw results: $RESULTS, logs: $LOG_DIR"
