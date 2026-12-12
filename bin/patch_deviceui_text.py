# PlatformIO runs this on each build, including after dependency reinstall.
Import("env")
import importlib.util
import os
import sys

root = env.subst("$PROJECT_DIR")
sys.path.insert(0, os.path.join(root, "fw"))
import deviceui_text
import rgb_cache
spec = importlib.util.spec_from_file_location("horizon_overlay_manager", os.path.join(root, "fw", "overlay.py"))
manager = importlib.util.module_from_spec(spec)
spec.loader.exec_module(manager)
dependencies = deviceui_text.installed(env.subst(os.path.join("$PROJECT_LIBDEPS_DIR", "$PIOENV")))
if not dependencies:
    raise RuntimeError("Horizon: device-ui missing; install pinned dependencies before building")
items = [item for dep in dependencies for item in deviceui_text.prepare(dep, manager)]
rgb_items = []
if env.subst("$PIOENV") in ("elecrow-adv-50-horizon", "elecrow-adv-70-horizon"):
    rgb_roots = rgb_cache.installed(env.subst(os.path.join("$PROJECT_LIBDEPS_DIR", "$PIOENV")))
    if not rgb_roots:
        raise RuntimeError("Horizon: LovyanGFX missing; cannot verify removal of retired 2.8.2 RGB patch")
    rgb_items = [item for dep in rgb_roots for item in rgb_cache.prepare(dep, manager, revert=True)]
for item in items:
    manager.apply_managed(item, False)

# 2.8.2 changed installed libdeps: updating project sources alone is not enough.
for item in rgb_items:
    manager.revert_managed(item, False)
