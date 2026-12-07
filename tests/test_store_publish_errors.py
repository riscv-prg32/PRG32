"""Store upload errors name their cause (prg32/store/utils.py post_multipart).

A publish without a token is refused by a Store that needs one with a CSRF
error meant for browsers; the message must say that no token was sent. A
Python with no CA certificates must say so instead of printing a traceback.
"""
import io
import ssl
import sys
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from prg32.store import utils  # noqa: E402

FILES = {"bundle": ("game.zip", b"PK\x03\x04", "application/zip")}


def http_error(code: int, body: bytes) -> urllib.error.HTTPError:
    return urllib.error.HTTPError("https://store.example/api/publish/bundle", code,
                                  "refused", {}, io.BytesIO(body))


class StorePublishErrorTests(unittest.TestCase):
    def publish_error(self, side_effect, token):
        with mock.patch.object(utils.urllib.request, "urlopen", side_effect=side_effect):
            with self.assertRaises(SystemExit) as raised:
                utils.post_multipart("https://store.example/api/publish/bundle", {}, FILES, token)
        return str(raised.exception)

    def test_refusal_without_token_says_no_token_was_sent(self):
        message = self.publish_error(
            http_error(400, b'{"error": "invalid or missing CSRF token"}'), None)
        self.assertIn("HTTP 400: invalid or missing CSRF token", message)
        self.assertIn("no Store token was sent", message)
        self.assertIn("--token", message)

    def test_empty_token_counts_as_no_token(self):
        message = self.publish_error(http_error(401, b'{"error": "login required"}'), "")
        self.assertIn("no Store token was sent", message)

    def test_refusal_with_token_has_no_token_hint(self):
        message = self.publish_error(
            http_error(400, b'{"error": "manifest.json is missing"}'), "secret")
        self.assertEqual(message, "publish failed: HTTP 400: manifest.json is missing")
        self.assertNotIn("secret", message)

    def test_server_error_without_token_has_no_token_hint(self):
        message = self.publish_error(http_error(500, b"oops"), None)
        self.assertNotIn("no Store token was sent", message)

    def test_missing_ca_certificates_are_named(self):
        reason = ssl.SSLCertVerificationError(1, "certificate verify failed")
        reason.verify_message = "unable to get local issuer certificate"
        message = self.publish_error(urllib.error.URLError(reason), "secret")
        self.assertIn("could not be verified (unable to get local issuer certificate)", message)
        self.assertIn("Install Certificates.command", message)
        self.assertIn("certifi", message)

    def test_other_network_errors_are_short(self):
        message = self.publish_error(urllib.error.URLError("Connection refused"), None)
        self.assertEqual(message, "publish failed: Connection refused")

    def test_request_carries_the_token_only_when_given(self):
        with_token = utils.multipart_request("https://s/x", {}, FILES, "abc")
        without = utils.multipart_request("https://s/x", {}, FILES, "")
        self.assertEqual(with_token.get_header("Authorization"), "Bearer abc")
        self.assertIsNone(without.get_header("Authorization"))


if __name__ == "__main__":
    unittest.main()
