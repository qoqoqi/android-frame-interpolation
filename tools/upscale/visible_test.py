import unittest

from visible import active, measure

DUMP = """
  - Output Layer 0x123(a1 SurfaceView[test.game/PlayActivity](BLAST)#1)
  - Output Layer 0x456(b2 SurfaceView[](BLAST)#2)
+ name:a1 SurfaceView[test.game/PlayActivity]#1(BLAST Consumer)1, id:1, w/h:240x426, usage:0
+ name:a1 SurfaceView[test.game/PlayActivity]#1(BLAST Consumer)1, id:2, w/h:240x426, usage:0
+ name:b2 SurfaceView[]#2(BLAST Consumer)2, id:3, w/h:320x240, usage:0
+ name:d4 SurfaceView[test.game/OldActivity]#3(BLAST Consumer)3, id:4, w/h:1080x1920, usage:0
"""


class SurfaceTest(unittest.TestCase):
    def test_visible_and_named_only(self):
        self.assertEqual(active(DUMP, 'test.game'), {'a1': '240x426'})

    def test_mixed_allocations(self):
        with self.assertRaises(ValueError):
            active(DUMP.replace('240x426', '720x1280', 1), 'test.game')

    def test_wrong_package(self):
        with self.assertRaises(ValueError):
            active(DUMP, 'test')

    def test_surface_change(self):
        dumps = iter([DUMP, DUMP.replace('a1', 'c3')])

        def adb(*cmd):
            if cmd[-1] == 'window':
                return 'mCurrentFocus=Window{1 u0 test.game/PlayActivity}'
            if cmd[-1] == 'SurfaceFlinger':
                return next(dumps)
            return 'mirror: SurfaceFlinger, apps only\nMIRROR 1920x1080 426x240 5 222'

        with self.assertRaisesRegex(ValueError, 'Layer or mirror'):
            measure(adb, 'probe.dex', 'test.game', 240)


if __name__ == '__main__':
    unittest.main()
