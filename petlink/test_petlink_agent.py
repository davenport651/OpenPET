#!/usr/bin/env python3
"""Agent session-bundle tests (v3.5.3): SRPK parsing for pack
push / mood-frame negotiation. No network, no keys.

Run: petlink/.venv/bin/python -m unittest test_petlink_agent
     (from petlink/)
"""

import binascii
import hashlib
import os
import struct
import tempfile
import unittest

import petlink_agent as agent


def make_pack(path, art_frames=17, postcard_slots=2):
    frames = [bytes([i + 1]) * agent.FRAME_BYTES
              for i in range(art_frames)]
    frames += [bytes(agent.FRAME_BYTES)] * postcard_slots
    payload = b"".join(frames)
    pc_first = art_frames if postcard_slots else 0
    crc_payload = payload
    if postcard_slots:
        start = pc_first * agent.FRAME_BYTES
        crc_payload = (payload[:start]
                       + bytes(postcard_slots * agent.FRAME_BYTES)
                       + payload[start + postcard_slots
                                 * agent.FRAME_BYTES:])
    crc = binascii.crc32(crc_payload) & 0xFFFFFFFF
    hsize = 64 + 4 * len(frames)
    header = struct.pack(
        "<4sHHIIBBHH26s16s", b"SRPK", 1, hsize, hsize + len(payload),
        crc, len(frames), 1, 128, 128, b"test-pack",
        bytes([postcard_slots, pc_first]) + bytes(14))
    offsets = b"".join(struct.pack("<I", hsize + i * agent.FRAME_BYTES)
                       for i in range(len(frames)))
    with open(path, "wb") as fh:
        fh.write(header + offsets + payload)
    return frames


class ParsePackTest(unittest.TestCase):
    def setUp(self):
        fd, self.path = tempfile.mkstemp(suffix=".pack.bin")
        os.close(fd)
        self.frames = make_pack(self.path)

    def tearDown(self):
        os.unlink(self.path)

    def test_parse_art_frames_excludes_postcard_slots(self):
        pack = agent.parse_pack(self.path)
        self.assertEqual(pack["name"], "test-pack")
        self.assertEqual(pack["art_count"], 17)
        self.assertEqual(len(pack["frames"]), 17)
        self.assertEqual(pack["frames"][15]["name"], "dead")
        self.assertEqual(pack["frames"][16]["name"], "working")

    def test_frame_hashes_match_sha256_16(self):
        pack = agent.parse_pack(self.path)
        for frame, raw in zip(pack["frames"], self.frames):
            self.assertEqual(
                frame["hash"],
                hashlib.sha256(raw).hexdigest()[:16])
            self.assertEqual(frame["bytes"], raw)

    def test_dead_slot_pinned_constant(self):
        self.assertEqual(agent.DEAD_SLOT, 15)
        self.assertEqual(agent.ART_NAMES[agent.DEAD_SLOT], "dead")

    def test_bad_magic_rejected(self):
        with open(self.path, "wb") as fh:
            fh.write(b"NOPE" + bytes(200))
        with self.assertRaises(ValueError):
            agent.parse_pack(self.path)

    def test_real_newyear_pack_parses(self):
        path = os.path.join(os.path.dirname(__file__), "..",
                            "themepacks", "chibi-sera-newyear.pack.bin")
        if not os.path.exists(path):
            self.skipTest("newyear pack not present")
        pack = agent.parse_pack(path)
        self.assertEqual(pack["art_count"], 17)
        names = [f["name"] for f in pack["frames"]]
        self.assertIn("dead", names)
        self.assertIn("working", names)


if __name__ == "__main__":
    unittest.main()
