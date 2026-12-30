"""Exercise the Windows shaderc fetch without credentials, network or game files."""
import hashlib
import io
from pathlib import Path
import runpy
import unittest
from unittest.mock import patch
import urllib.error


fetch = runpy.run_path(str(Path(__file__).with_name("stage_shaderc.py")))["pinned"]
OBJECT = "example/repo/123abc/path/file"
BODY = b"pinned bytes"
SHA = hashlib.sha256(BODY).hexdigest()


def failure(code):
    return urllib.error.HTTPError("url", code, "test", {}, None)


def payload(body=BODY, length=None):
    stream = io.BytesIO(body)
    stream.headers = {"Content-Length": str(len(body) if length is None else length)}
    return stream


class PinnedDownload(unittest.TestCase):
    def exercise(self, responses, error=None):
        with patch("time.sleep"), patch("urllib.request.urlopen", side_effect=responses) as calls:
            if error is None:
                self.assertEqual(fetch(OBJECT, SHA), BODY)
            else:
                with self.assertRaises(error):
                    fetch(OBJECT, SHA)
        self.assertEqual(calls.call_count, len(responses))
        for index, call in enumerate(calls.call_args_list):
            request = call.args[0]
            if index % 2:
                self.assertEqual(request.full_url,
                                 "https://api.github.com/repos/example/repo/contents/path/file?ref=123abc")
                self.assertEqual(request.get_header("Accept"), "application/vnd.github.raw+json")
                self.assertFalse(request.has_header("Authorization"))
            else:
                self.assertEqual(request, "https://raw.githubusercontent.com/" + OBJECT)

    def test_primary(self):
        self.exercise([payload()])

    def test_busy_cdn(self):
        self.exercise([failure(503), payload()])

    def test_api_unavailable(self):
        self.exercise([failure(503), failure(403), payload()])

    def test_last_attempt(self):
        self.exercise([failure(502), failure(503), TimeoutError(), payload()])

    def test_exhausted(self):
        self.exercise([failure(503) for _ in range(4)], urllib.error.HTTPError)

    def test_truncated_input(self):
        self.exercise([payload(b"short", length=len(BODY)), payload()])

    def test_oversized_input(self):
        self.exercise([payload(b"x" * (8 * 1024**2 + 1))], ValueError)

    def test_bad_primary_digest(self):
        self.exercise([payload(b"changed")], ValueError)

    def test_bad_alternate_digest(self):
        self.exercise([failure(503), payload(b"changed")], ValueError)


if __name__ == "__main__":
    unittest.main()
