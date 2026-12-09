"""Password hashing (argon2id), opaque tokens and email codes."""

from __future__ import annotations

import hashlib
import hmac
import secrets

from argon2 import PasswordHasher
from argon2.exceptions import InvalidHashError, VerificationError, VerifyMismatchError

# argon2id, 64 MiB, 3 passes, 4 lanes (RFC 9106's second recommended option)
_ph = PasswordHasher(time_cost=3, memory_cost=64 * 1024, parallelism=4)
# a fixed hash to verify against when the account does not exist, so a login takes the same time either way
_DUMMY = _ph.hash(secrets.token_urlsafe(16))


def hash_password(pw: str) -> str:
    return _ph.hash(pw)


def verify_password(stored: str | None, pw: str) -> bool:
    try:
        return _ph.verify(stored or _DUMMY, pw) and stored is not None
    except (VerifyMismatchError, VerificationError, InvalidHashError):
        return False


def needs_rehash(stored: str) -> bool:
    try:
        return _ph.check_needs_rehash(stored)
    except InvalidHashError:
        return False


def new_token() -> str:
    return secrets.token_urlsafe(32)


def token_hash(tok: str) -> str:
    return hashlib.sha256(tok.encode()).hexdigest()


def new_code() -> str:
    return f"{secrets.randbelow(1_000_000):06d}"


def code_hash(link_hash: str, code: str) -> str:
    # bound to its token, so equal codes of two tokens hash differently
    return hmac.new(link_hash.encode(), code.encode(), hashlib.sha256).hexdigest()


def const_eq(a: str, b: str) -> bool:
    return hmac.compare_digest(a.encode(), b.encode())
