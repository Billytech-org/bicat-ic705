# SPDX-License-Identifier: LicenseRef-BICAT-Proprietary  (c) 2026 Billy G. Alexander
# Sources: docs/rewrite/patcher/SPEC.md section 11.1 (refusal classes).
"""Refusal classes of the patch process."""

CLASSES = ('BAD_PATCH', 'INPUT_MD5', 'CONTAINER', 'MAIN_MD5', 'OP_RANGE', 'PATCHED_MAIN_MD5', 'BOOTSTRAP_MD5',
           'PATCHED_BOOTSTRAP_MD5', 'BOOTSTRAP_INVALID', 'SLOT_OVERFLOW', 'OUTPUT_MD5')


class Refusal(Exception):
    """The patcher refuses: cls is one of CLASSES, message is for the user."""

    def __init__(self, cls, message):
        assert cls in CLASSES, cls
        super().__init__('%s: %s' % (cls, message))
        self.cls = cls
        self.message = message
