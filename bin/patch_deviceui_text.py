# PlatformIO runs this on each build, including after dependency reinstall.
Import("env")
import importlib.util
import os
import sys

root = env.subst("$PROJECT_DIR")
sys.path.insert(0, os.path.join(root, "fw"))
import deviceui_text
spec = importlib.util.spec_from_file_location("germes_overlay_manager", os.path.join(root, "fw", "overlay.py"))
manager = importlib.util.module_from_spec(spec)
spec.loader.exec_module(manager)
dependencies = deviceui_text.installed(env.subst(os.path.join("$PROJECT_LIBDEPS_DIR", "$PIOENV")))
if not dependencies:
    raise RuntimeError("Germes: device-ui missing; install pinned dependencies before building")
items = [item for dep in dependencies for item in deviceui_text.prepare(dep, manager)]
for item in items:
    manager.apply_managed(item, False)
