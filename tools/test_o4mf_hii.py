"""Walk the on-disk Setup form for every fan and point selection."""
from struct import unpack_from
import unittest
from uuid import UUID

import o4mf_hii as h


def visible(package, channel, point):
    fields, actions, images = [], [], []
    selection = {h.FIELD: channel, h.FIELD + 1: point}
    stack = []
    i, end = 24, 20 + int.from_bytes(package[20:23], "little")
    assert package[23] == 2
    while i < end:
        op, flags = package[i:i+2]
        length = flags & 127
        assert 2 <= length <= end-i
        if op == 41:
            stack.pop()
        if flags & 128:
            show = True
            if op == 10:
                assert package[i+2:i+4] == b'\x12\x86' and package[i+8:i+12] == b'\x17\x02\x29\x02'
                qid, value = unpack_from("<HH", package, i+4)
                show = selection[qid] == value
            stack.append(show)
        if all(stack):
            if op in (5, 7):
                fields.append(unpack_from("<H", package, i+10)[0])
            if op in (12, 15):
                actions.append(unpack_from("<H", package, i+6)[0])
            if op == 4:
                images.append(unpack_from("<H", package, i+2)[0])
        i += length
    assert not stack
    return fields, actions, images


class NativeForm(unittest.TestCase):
    def test_choices(self):
        package = h.form_packages()
        self.assertTrue(package in (h.BUILD / "O4MFanDxe.efi").read_bytes())
        usb = (h.BUILD / "native-test/EFI/BOOT/BOOTX64.EFI").read_bytes()
        self.assertFalse(h.FORMSET in usb)
        self.assertTrue("自定义风扇速度  [TEST]".encode("utf-16-le") in usb)
        # The test app uses its own GUID in both the formset and the varstore.
        test_guid = UUID("46227bd2-1198-456a-ad88-25528041dc6e").bytes_le
        form = package[20:20+int.from_bytes(package[20:23],"little")]
        self.assertTrue(form.replace(h.FORMSET, test_guid) in usb)
        for c in range(3):
            for p in range(5):
                with self.subTest(fan=c+1, point=p+1):
                    offset = 2 + 10*c + 2*p
                    self.assertEqual(visible(package, c, p),
                        ([0, 1, offset, offset+1, 32, 33, 34], [h.SAVE, h.RESTORE], [1]))


if __name__ == "__main__":
    unittest.main()
