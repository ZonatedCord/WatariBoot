# SPDX-License-Identifier: MIT
"""Host tests of check_licence.py: negative fixtures for every rule (TEST-STRATEGY 2)."""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import check_licence  # noqa: E402


def make_tree(files):
    d = tempfile.TemporaryDirectory()
    for rel, text in files.items():
        p = os.path.join(d.name, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            f.write(text)
    return d


MIT = "/* SPDX-License-Identifier: MIT */\n"
PATCH_OK = ("Subject: x\n---\ndiff -urN a/hw/x.c b/hw/x.c\n--- a/hw/x.c\n+++ b/hw/x.c\n@@ -0,0 +1,3 @@\n"
            "+/* SPDX-License-Identifier: GPL-2.0-or-later */\n+int x;\n+int y;\n")
PATCH_NOTAG = PATCH_OK.replace("+/* SPDX-License-Identifier: GPL-2.0-or-later */\n", "+/* no tag */\n")
PATCH_EDIT = ("diff -urN a/hw/x.c b/hw/x.c\n--- a/hw/x.c\n+++ b/hw/x.c\n@@ -1,2 +1,3 @@\n int a;\n+int b;\n int c;\n")


class CheckLicence(unittest.TestCase):
    def fails(self, files):
        d = make_tree(files)
        try:
            return check_licence.run(d.name)
        finally:
            d.cleanup()

    def test_clean_tree(self):
        self.assertEqual(self.fails({
            "el2/boot/a.c": MIT + '#include "boot.h"\n',
            "tools/m1bench/x.py": "# SPDX-License-Identifier: MIT\n",
            "tools/qemu-watari/patches/0001-x.patch": PATCH_OK,
            "tools/qemu-watari/build.sh": "#!/bin/sh\n# SPDX-License-Identifier: GPL-2.0-or-later\n",
        }), [])

    def test_qemu_include_in_el2(self):
        f = self.fails({"el2/boot/a.c": MIT + '#include "qemu/osdep.h"\n'})
        self.assertTrue(any("includes a QEMU header" in x for x in f))

    def test_qemu_include_angle_in_m1bench(self):
        f = self.fails({"tools/m1bench/p.c": MIT + "#include <hw/arm/virt.h>\n"})
        self.assertTrue(any("includes a QEMU header" in x for x in f))

    def test_include_in_a_comment_is_ignored(self):
        self.assertEqual(self.fails({"el2/boot/a.c": MIT + '// #include "qemu/osdep.h"\n/* #include "qapi/error.h" */\n'}), [])

    def test_include_in_a_multiline_comment_is_ignored(self):
        self.assertEqual(self.fails({"el2/boot/a.c": MIT + '/*\n#include "qemu/osdep.h"\n*/\n'}), [])

    def test_hw_path_that_is_not_qemus(self):
        # the project's own el2/include headers may live under a hw/ looking name
        self.assertEqual(self.fails({"el2/boot/a.c": MIT + '#include "hw_regs.h"\n#include "wel2_hw/x.h"\n'}), [])

    def test_mit_tag_missing(self):
        f = self.fails({"tools/m1bench/x.py": "print(1)\n"})
        self.assertTrue(any("no SPDX-License-Identifier: MIT" in x for x in f))

    def test_gpl_tag_in_mit_tree(self):
        f = self.fails({"tools/m1bench/x.py": "# SPDX-License-Identifier: GPL-2.0-or-later\n"})
        self.assertTrue(any("GPL tag inside the MIT tree" in x for x in f))

    def test_new_file_in_patch_without_gpl_tag(self):
        f = self.fails({"tools/qemu-watari/patches/0004-x.patch": PATCH_NOTAG})
        self.assertTrue(any("new file" in x and "no GPL" in x for x in f))

    def test_edit_of_an_existing_file_needs_no_tag(self):
        self.assertEqual(self.fails({"tools/qemu-watari/patches/0004-x.patch": PATCH_EDIT}), [])

    def test_island_file_without_gpl_tag(self):
        f = self.fails({"tools/qemu-watari/build.sh": "#!/bin/sh\necho hi\n"})
        self.assertTrue(any("GPL-2.0-or-later" in x for x in f))


class RealTree(unittest.TestCase):
    def test_repository_is_clean(self):
        self.assertEqual(check_licence.main([]), 0)


if __name__ == "__main__":
    unittest.main()
