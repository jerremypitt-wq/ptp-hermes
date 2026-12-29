"""USB snapshot agreement and comparison of independent BAT meter traces."""
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import patch
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"audit"))
import display35


class Compare(unittest.TestCase):
    def test_capture_and_duplicate(self):
        line = ("HZSC/1 SCREEN run=0041ec00 t=400 mode=fast mhz=40 seq=1 from=2 to=4 tap=1 hold=40 "
                "first=17 end=110 draw=107 px=140000 parts=3 pixels=200000 blocks=6 reused=1")
        s = display35.snapshot(line)
        self.assertEqual(s["hold"]+s["end"],150)
        with self.assertRaises(ValueError):
            display35.snapshot(line.replace("end=110", "end=11"))
        data = display35.Samples(s)
        self.assertFalse(data.add(s))
        self.assertTrue(data.add(dict(s,seq=2)))
        self.assertFalse(data.add(dict(s,seq=3,tap=0)))
        self.assertEqual(len(data.rows),1)
        with self.assertRaises(ValueError):
            data.add(dict(s,seq=4,mode="spi"))
        with self.assertRaises(ValueError):
            data.add(dict(s,run="a9180000"))
        with self.assertRaises(ValueError):
            data.add(dict(s,seq=5))

    def test_interrupt_during_mode_change_restores_fast(self):
        with tempfile.TemporaryDirectory() as directory:
            args = SimpleNamespace(mode="dma", seconds=1, output=Path(directory)/"t.csv")
            def respond(link, mode=None):
                commands.append(mode)
                if mode=="dma":
                    raise KeyboardInterrupt
                return {"mode":"fast"}
            commands = []
            with patch.object(display35, "connect"), patch.object(display35, "request", respond):
                with self.assertRaisesRegex(ValueError, "No tap"):
                    display35.capture(args)
            self.assertIn("fast", commands)
            self.assertIsNone(commands[-1])

    def test_bat(self):
        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory)/"bat.csv"
            trace.write_text("s,mA,V\n0,100,4\n1,200,4\n3,100,4\n")
            self.assertEqual(display35.battery(trace), (3,150,0.5))
            for bad in ("0,2,3\n0,5,4", "1,nan,4\n2,1,4", "1,-2,4\n2,1,4", "1,2,4"):
                trace.write_text("s,mA,V\n"+bad)
                with self.assertRaises(ValueError):
                    display35.battery(trace)


if __name__ == "__main__":
    unittest.main()
