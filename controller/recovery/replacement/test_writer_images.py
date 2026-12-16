"""Exercise mkchip.main against in-memory synthetic inputs only."""
import io
import sys
import unittest
from unittest.mock import patch

from test_journal import BOARDS, COMPACT, SMALL, initial, records
from journal import BLANK, HOME, SECTOR, Journal
import mkchip


def image(size, loader=False):
    body = bytearray(b'\xff' * (size - 2))
    body[:3] = b'\x00\x40\x02'
    if loader:
        body[-4:] = b'LDR' + bytes([COMPACT['LDR_LAYOUT']])
    return body + (mkchip.crc16(body) ^ 0xffff).to_bytes(2, 'little')


def build(base, config):
    inputs = dict(app=image(COMPACT['IMAGE_SIZE']),
                  loader=image(COMPACT['LDR_LOADER_LEN'], True),
                  config=config, base=base)
    output = io.BytesIO()

    def opened(name, mode):
        if (name, mode) == ('out', 'wb'):
            return output
        return io.BytesIO(inputs[name])

    argv = ['mkchip', '--app', 'app', '--loader', 'loader', '--config', 'config',
            '--base', 'base', '-o', 'out']
    with patch.object(sys, 'argv', argv), patch.object(mkchip, 'open', opened, create=True):
        mkchip.main()
    return output.getvalue()


class WriterImages(unittest.TestCase):
    def test_base_carries_committed_redo_across_config_change(self):
        self.assertEqual(HOME, COMPACT['CONFIG_START'])
        stage = COMPACT['LDR_STAGE']
        for size, board in BOARDS.items():
            with self.subTest(board=board):
                addr = stage + COMPACT['LDR_LOADER_LEN'] if size == SMALL else 0x100000
                j = Journal(size, addr, 1)
                old, new, released, _ = records(board)
                state = initial(j, old)
                for step in j.replace(state, new):
                    step.apply(state)
                    if j.pending(state):
                        break
                base = bytearray(b'\xff' * size)
                base[stage - 1:stage + 1] = b'XX'
                for offset, data in state.items():
                    base[offset:offset + SECTOR] = data
                chip = build(base, released)
                self.assertEqual(len(chip), size)
                self.assertEqual(chip[stage - 1:stage + 1], b'\xffX')
                after = {a: chip[a:a + SECTOR] for a in state}
                self.assertTrue(after[HOME] == released.ljust(SECTOR, b'\xff'))
                self.assertTrue(after[addr] == state[addr] != BLANK)
                self.assertTrue(j.pending(after) == new.ljust(SECTOR, b'\xff'))


if __name__ == '__main__':
    unittest.main()
