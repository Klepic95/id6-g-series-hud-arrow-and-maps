"""MapProject: the arrow sender (rgkombi.cpp) with the iDrive row "Map in cluster instead of arrows".
The arrows step aside only while the CarPlay map is really available (the hook's marker /dev/shmem/carplaymap-wanted);
otherwise the driver gets the arrows. While an arrow is shown, /dev/shmem/nbt-aad-kombi-nav.shown tells the map player to wait.
Runs with st1ng's own fake KOMBI harness (tests/test_rgkombi.py)."""
import os
import unittest
from pathlib import Path

import tests.test_rgkombi as base

SHM = Path('/dev/shmem')
WANTED = SHM / 'carplaymap-wanted'
ARROW = SHM / 'nbt-aad-kombi-nav.shown'


class MapMode(base.RgKombi):
    def setUp(self):
        super().setUp()
        SHM.mkdir(exist_ok=True)
        for f in (WANTED, ARROW, SHM / 'carplaymap-request', SHM / 'carplaymap-failed'):
            if f.exists():
                f.unlink()
        self.addCleanup(lambda: [f.unlink() for f in (WANTED, ARROW) if f.exists()])

    def route(self):
        self.msg(0x5202, base.maneuver(0, 1, 'Main Street'))
        self.msg(0x5201, base.update())

    def test_map_available_no_arrows(self):
        (self.cfg / 'cluster_map').write_text('1')
        WANTED.write_text('')
        self.start()
        self.route()
        self.assertEqual(len(self.wait_requests(1, timeout=3)), 0, self.logtext())
        self.assertIn('map mode: arrows step aside', self.logtext())
        self.assertFalse(ARROW.exists())

    def test_switch_on_but_no_map_gives_arrows(self):
        (self.cfg / 'cluster_map').write_text('1')          # map wanted by the driver, but the iPhone sends no map
        self.start()
        self.route()
        self.assertEqual(len(self.wait_requests(97)), 97, self.logtext())
        self.assertTrue(ARROW.exists())
        self.assertEqual(ARROW.read_text().strip(), str(self.p.pid))

    def test_map_arrives_and_goes(self):
        (self.cfg / 'cluster_map').write_text('1')
        self.start()
        self.route()
        self.assertEqual(len(self.wait_requests(97)), 97)  # no map yet: arrows
        WANTED.write_text('')                               # the map becomes available
        cancel = self.wait_requests(6, timeout=4)
        self.assertEqual(len(cancel), 6, self.logtext())  # our arrow cleared (factory cancel) before the map takes over
        self.assertFalse(ARROW.exists())
        WANTED.unlink()                                     # the iPhone withdraws the map
        self.msg(0x5201, base.update(metres=400, text='400 m'))
        self.assertEqual(len(self.wait_requests(97)), 97, self.logtext())  # arrows back
        self.assertTrue(ARROW.exists())

    def test_switch_off_arrows_even_with_map(self):
        WANTED.write_text('')                               # map available, but the row is unticked
        self.start()
        self.route()
        self.assertEqual(len(self.wait_requests(97)), 97)


# only the tests above, not the inherited ones (they run in test_rgkombi.py)
for _name in dir(base.RgKombi):
    if _name.startswith('test') and _name not in MapMode.__dict__:
        setattr(MapMode, _name, None)

if __name__ == '__main__':
    unittest.main()
