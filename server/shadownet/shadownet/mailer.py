"""Outgoing mail: SMTP (the local postfix, or a relay set in the config) or an in-memory outbox for tests."""

from __future__ import annotations

import logging
import smtplib
import ssl
import threading
from email.message import EmailMessage
from email.utils import formatdate, make_msgid

from .config import Settings

log = logging.getLogger("shadownet.mail")


class Mailer:
    def __init__(self, settings: Settings):
        self.s = settings
        self.outbox: list[EmailMessage] = []

    def send(self, to: str, subject: str, body: str) -> None:
        msg = EmailMessage()
        msg["From"] = self.s.mail_from
        msg["To"] = to
        msg["Subject"] = subject
        msg["Date"] = formatdate(localtime=False)
        domain = self.s.mail_from.rsplit("@", 1)[-1].strip(">").strip()
        msg["Message-ID"] = make_msgid(domain=domain or None)
        msg.set_content(body)
        if self.s.mail_mode == "log":
            self.outbox.append(msg)
            return
        # send in the background: the request does not wait for (or reveal) the SMTP result
        threading.Thread(target=self._smtp, args=(msg,), daemon=True).start()

    def _smtp(self, msg: EmailMessage) -> None:
        s = self.s
        try:
            if s.smtp_ssl:
                conn: smtplib.SMTP = smtplib.SMTP_SSL(s.smtp_host, s.smtp_port, timeout=20,
                                                      context=ssl.create_default_context())
            else:
                conn = smtplib.SMTP(s.smtp_host, s.smtp_port, timeout=20)
            with conn:
                if s.smtp_starttls:
                    conn.starttls(context=ssl.create_default_context())
                if s.smtp_user:
                    conn.login(s.smtp_user, s.smtp_password)
                conn.send_message(msg)
            log.info("mail sent: %s", msg["Subject"])
        except Exception as e:  # noqa: BLE001 - logged, never raised into a request
            log.error("mail failed (%s): %s", msg["Subject"], type(e).__name__)
