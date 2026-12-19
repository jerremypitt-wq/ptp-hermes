"""An unchanged overlay must not invalidate compilation through header mtimes."""
from pathlib import Path
import os
import tempfile
import unittest
from test_overlay_storage import make_fw, run_overlay, overlay

class IncrementalOverlay(unittest.TestCase):
 def test_repeat_preserves_all_source_mtimes_and_panel_switch_updates(self):
  with tempfile.TemporaryDirectory() as d:
   fw=make_fw(Path(d)/'fw')
   def run(panel):
    r=run_overlay(fw,'--panel',panel)
    self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   run('50')
   files=list((fw/'src').rglob('*'))
   stamp=1600000000000000000
   for p in files:
    if p.is_file():os.utime(p,ns=(stamp,stamp))
   run('50')
   for p in files:
    if p.is_file():self.assertEqual(p.stat().st_mtime_ns,stamp,str(p))
   run('35')
   self.assertIn('define HORIZON_PANEL_35',(fw/'src/horizon/horizon_target.h').read_text())
   self.assertNotEqual((fw/'src/horizon/config.h').stat().st_mtime_ns,stamp)
 def test_comparison_uses_bytes_not_size_or_timestamp_and_dry_is_readonly(self):
  with tempfile.TemporaryDirectory() as d:
   src=Path(d)/'a';dst=Path(d)/'b';src.write_bytes(b'new');dst.write_bytes(b'old')
   self.assertTrue(overlay.copy_if_changed(src,dst,True));self.assertEqual(dst.read_bytes(),b'old')
   self.assertTrue(overlay.copy_if_changed(src,dst));self.assertEqual(dst.read_bytes(),b'new')
   self.assertFalse(overlay.copy_if_changed(src,dst))
if __name__=='__main__':unittest.main()
