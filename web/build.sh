#!/usr/bin/env bash
# Assembles the Companion 2.0 web site from the repo, with firmware that is already built.
#
#   web/build.sh OUT_DIR [--rak FILE.uf2] [--t114 FILE.uf2]
#
# The firmware defaults to .pio/build/<env>/firmware.uf2 (pio run -e <env> -t create_uf2). A missing one is
# reported and its download marked as not available. Also copies docs/map_maker.html to map/index.html, and runs
# tools/web-preview/build.sh OUT_DIR/map if that script exists (the map maker's live preview).
# REPO_URL, BRANCH and COMMIT default to GitHub Actions' values, else to the fork and git.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/.." && pwd)"
[[ $# -ge 1 ]] || { echo "usage: $0 OUT_DIR [--rak FILE.uf2] [--t114 FILE.uf2]" >&2; exit 2; }
out="$1"; shift
rak="$repo/.pio/build/RAK_4631_companion_v2/firmware.uf2"
t114="$repo/.pio/build/Heltec_t114_companion_v2/firmware.uf2"
while [[ $# -gt 0 ]]; do
  case "$1" in
    --rak) rak="$2"; shift 2 ;;
    --t114) t114="$2"; shift 2 ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done

REPO_URL="${REPO_URL:-${GITHUB_SERVER_URL:-https://github.com}/${GITHUB_REPOSITORY:-NateBrune/MeshCore}}"
BRANCH="${BRANCH:-${GITHUB_REF_NAME:-feature/companion-v2}}"
COMMIT="${COMMIT:-${GITHUB_SHA:-$(git -C "$repo" rev-parse HEAD)}}"

rm -rf "$out"
mkdir -p "$out/img" "$out/firmware" "$out/map"
cp "$here/style.css" "$out/"
cp "$here"/img/*.png "$out/img/"
cp "$repo/docs/map_maker.html" "$out/map/index.html"

copy_fw() {   # SRC NAME
  if [[ -f "$1" ]]; then cp "$1" "$out/firmware/$2"; else echo "warning: no $1, the download of $2 is marked not available" >&2; fi
}
copy_fw "$rak" meshcore-companion-v2-rak4631.uf2
copy_fw "$t114" meshcore-companion-v2-t114.uf2

if [[ -f "$repo/tools/web-preview/build.sh" ]]; then
  echo "tools/web-preview/build.sh $out/map"
  bash "$repo/tools/web-preview/build.sh" "$out/map"
fi

# the page, with what was built filled in, and the same for scripts
REPO_URL="$REPO_URL" BRANCH="$BRANCH" COMMIT="$COMMIT" python3 - "$here/index.html" "$out" "$repo" <<'PY'
import datetime, hashlib, html, json, os, re, sys
src, out, repo = sys.argv[1:4]
env = os.environ
commit = env["COMMIT"]
m = re.search(r'#define FIRMWARE_VERSION "([^"]+)"', open(os.path.join(repo, "examples/companion_radio/MyMesh.h")).read())
info = {"commit": commit, "branch": env["BRANCH"], "built": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M UTC"),
        "base_version": m.group(1) if m else "?", "files": {}}
subs = {"@REPO_URL@": env["REPO_URL"], "@BRANCH@": env["BRANCH"], "@COMMIT@": commit[:8],
        "@COMMIT_URL@": f'{env["REPO_URL"]}/commit/{commit}', "@BUILD_DATE@": info["built"], "@BASE_VERSION@": info["base_version"]}
for key, name in (("RAK", "meshcore-companion-v2-rak4631.uf2"), ("T114", "meshcore-companion-v2-t114.uf2")):
    path = os.path.join(out, "firmware", name)
    if os.path.exists(path):
        data = open(path, "rb").read()
        sha = hashlib.sha256(data).hexdigest()
        info["files"][key.lower()] = {"name": name, "bytes": len(data), "sha256": sha}
        subs[f"@{key}_HREF@"] = f"firmware/{name}"
        subs[f"@{key}_SIZE@"] = f"{len(data) / 1048576:.2f} MB &middot; SHA-256 <code title=\"{sha}\">{sha[:12]}&hellip;</code>"
    else:
        subs[f"@{key}_HREF@"] = "#download"
        subs[f"@{key}_SIZE@"] = "not available in this build"
page = open(src).read()
for k, v in subs.items():
    page = page.replace(k, v if k.endswith("_SIZE@") else html.escape(v, quote=True))
left = sorted(set(re.findall(r"@[A-Z0-9_]+@", page)))
if left:
    sys.exit(f"index.html: nothing to fill in for {left}")
open(os.path.join(out, "index.html"), "w").write(page)
json.dump(info, open(os.path.join(out, "firmware", "firmware.json"), "w"), indent=2)
print(f"{out}: commit {commit[:8]}, {len(info['files'])} firmware files")
PY
du -sh "$out" | sed 's/^/site: /'
