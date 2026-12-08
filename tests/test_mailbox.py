import unittest
from pathlib import Path

from zerolink import mailbox
from zerolink.demo import make_b2f

from .helpers import FIXTURES, SandboxTest


class ParseB2F(unittest.TestCase):
    def test_parses_message_written_by_pat(self):
        msg = mailbox.read_message(FIXTURES / "pat-compose.b2f")
        self.assertEqual(msg.subject, "Test subj")
        self.assertEqual(msg.sender, "N0CALL")
        self.assertEqual(msg.to, ["someone@example.com"])  # SMTP: prefix stripped
        self.assertEqual(msg.cc, ["N0TEST"])
        self.assertEqual(msg.body, "Hello from ZeroLink\nline 2\n")
        self.assertIsNotNone(msg.date)
        self.assertEqual(msg.mid, "VYB2SD3RWTLP")

    def test_attachments(self):
        body = b"See attached\r\n"
        att = b"\x00\x01binary\xff"
        raw = (b"Mid: ABC123\r\nBody: %d\r\nFile: %d photo.jpg\r\nFrom: W1AW\r\n"
               b"Subject: pic\r\nTo: N0CALL\r\n\r\n" % (len(body), len(att))) + body + b"\r\n" + att
        msg = mailbox.parse_b2f(raw, Path("ABC123.b2f"))
        self.assertEqual(msg.body, "See attached\n")
        self.assertEqual(len(msg.attachments), 1)
        self.assertEqual(msg.attachments[0].name, "photo.jpg")
        self.assertEqual(msg.attachments[0].data, att)

    def test_utf8_charset(self):
        body = "Grüße".encode("utf-8")
        raw = (b"Mid: X\r\nBody: %d\r\nContent-Type: text/plain; charset=UTF-8\r\n\r\n"
               % len(body)) + body
        self.assertEqual(mailbox.parse_b2f(raw).body, "Grüße")

    def test_roundtrip_demo_message(self):
        raw = make_b2f("MID1", "W1AW", "N0CALL", "Hi", "2026/12/08 10:00", "a\nb")
        msg = mailbox.parse_b2f(raw)
        self.assertEqual((msg.sender, msg.subject, msg.body), ("W1AW", "Hi", "a\nb\n"))

    def test_quote_body(self):
        msg = mailbox.parse_b2f(make_b2f("M", "W1AW", "N0CALL", "s", "2026/12/08 10:00", "hello"))
        self.assertIn("> hello", mailbox.quote_body(msg))


class MailboxFolders(SandboxTest):
    def test_list_count_move_delete(self):
        mb = mailbox.Mailbox("n0call")
        inbox = mb.folder_path("in")
        inbox.mkdir(parents=True)
        for i, date in enumerate(["2026/12/01 10:00", "2026/12/05 10:00"]):
            (inbox / f"M{i}.b2f").write_bytes(make_b2f(f"M{i}", "W1AW", "N0CALL", f"s{i}", date, "x"))
        self.assertEqual(mb.count("in"), 2)
        msgs = mb.list("in")
        self.assertEqual([m.mid for m in msgs], ["M1", "M0"])  # newest first
        mb.move(msgs[0], "archive")
        self.assertEqual((mb.count("in"), mb.count("archive")), (1, 1))
        mb.delete(msgs[1])
        self.assertEqual(mb.count("in"), 0)
        self.assertEqual(mb.list("sent"), [])
