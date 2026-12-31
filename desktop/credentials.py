"""Encrypted storage for an optional real Adobe ID, set up once via setup_credentials.py.
Kids never see or need this -- bookend_service.py signs in anonymously when no saved
credentials exist, which is enough for most library distributors.

This keeps the password out of plain sight in casual file browsing (encrypted at rest,
key file kept mode 600) -- it is not a defense against someone with full access to this
laptop's file system, who could read both files and decrypt them like any other locally
saved password. That tradeoff is what lets the main flow stay configuration-free.
"""
import os

from cryptography.fernet import Fernet

STATE_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "adept_state")
KEY_PATH = os.path.join(STATE_DIR, "credentials.key")
ENC_PATH = os.path.join(STATE_DIR, "credentials.enc")


def _get_or_create_key():
    os.makedirs(STATE_DIR, exist_ok=True)
    if os.path.exists(KEY_PATH):
        with open(KEY_PATH, "rb") as f:
            return f.read()
    key = Fernet.generate_key()
    fd = os.open(KEY_PATH, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(key)
    return key


def save_credentials(adobe_id, password):
    key = _get_or_create_key()
    token = Fernet(key).encrypt(f"{adobe_id}\n{password}".encode("utf-8"))
    fd = os.open(ENC_PATH, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(token)


def load_credentials():
    """Returns an (adobe_id, password) pair, or None if nothing has been saved."""
    if not os.path.exists(ENC_PATH) or not os.path.exists(KEY_PATH):
        return None
    with open(KEY_PATH, "rb") as f:
        key = f.read()
    with open(ENC_PATH, "rb") as f:
        token = f.read()
    adobe_id, password = Fernet(key).decrypt(token).decode("utf-8").split("\n", 1)
    return adobe_id, password


def clear_credentials():
    for path in (ENC_PATH, KEY_PATH):
        if os.path.exists(path):
            os.remove(path)
