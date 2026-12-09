"""Execute actual application entry point with platform/display/RF doubles."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
FIX=ROOT/'tools/tests/fixtures/native_app'


class NativeApp(unittest.TestCase):
    def test_runtime(self):
        cxx=shutil.which('g++')
        if not cxx:
            self.skipTest('g++ unavailable')
        app=(ROOT/'native-app/src/main.cpp').read_text()
        include='#include "../../variants/elecrow-adv-70/config.h"'
        self.assertEqual(app.count(include),1)
        # Only the actual board driver's include is replaced. All sketch logic
        # including setup/loop, command parsing, arming and RadioLib calls stays.
        app=app.replace(include,'#include "Panel.h"')
        template=(FIX/'runtime.cpp').read_text()
        flags=['-std=c++17','-Wall','-Wextra','-Werror']
        if os.environ.get('HORIZON_APP_SANITIZE')=='1':
            flags+=['-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined']
        with tempfile.TemporaryDirectory() as tmp:
            source=Path(tmp)/'runtime.cpp'; binary=Path(tmp)/'runtime'
            source.write_text(template.replace('// @APP@',app))
            subprocess.run([cxx,*flags,'-I',str(FIX),str(source),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)


if __name__=='__main__':
    unittest.main()
