#!/usr/bin/env python3
"""Laptop-side Bookend backend: fulfils an ACSM ticket locally, then sends the EPUB to a
Kobo running KOReader's LocalSend receiver (over WiFi, no cable). No UI lives here --
see bookend_service.py for the actual app.

The actual ADEPT protocol work (signing, nonces, XML envelopes, crypto) happens in
libbookend_adept.so -- the same native code the on-device KOReader plugin uses (see
native/ and koplugin/bookend.koplugin/main.lua), built here against this machine's own
system OpenSSL/libzip/curl instead of cross-compiled for the Kobo -- see
build/build-desktop.sh and native/CMakeLists.txt's HOST_BUILD option. This file only
wires that same C API up to Python (ctypes) instead of KOReader's LuaJIT FFI, and adds a
LocalSend v2 sender (https://github.com/localsend/protocol) to push the result over.
"""
import ctypes
import os
import socket
import threading
import uuid

import requests
import urllib3

urllib3.disable_warnings(urllib3.exceptions.InsecureRequestWarning)

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
SO_PATH = os.path.join(SCRIPT_DIR, "..", "native", "build", "libbookend_adept_host.so")
ADEPT_DIR = os.path.join(SCRIPT_DIR, "adept_state")

LOCALSEND_PORT = 53317


# ─── Native ADEPT bridge (ctypes, mirrors koplugin/bookend.koplugin/main.lua's FFI) ───

class KoadeptHttpRequest(ctypes.Structure):
    _fields_ = [
        ("url", ctypes.c_char_p),
        ("post_data", ctypes.c_char_p),  # binary-safe; use post_len, not strlen
        ("post_len", ctypes.c_int),
        ("content_type", ctypes.c_char_p),
    ]


class KoadeptHttpResponse(ctypes.Structure):
    _fields_ = [
        ("ok", ctypes.c_int),
        ("body", ctypes.POINTER(ctypes.c_ubyte)),
        ("body_len", ctypes.c_int),
        ("content_type", ctypes.c_char * 128),
        ("error", ctypes.c_char * 256),
    ]


KoadeptHttpFn = ctypes.CFUNCTYPE(None, ctypes.POINTER(KoadeptHttpRequest), ctypes.POINTER(KoadeptHttpResponse))

_libc = ctypes.CDLL("libc.so.6")
_libc.malloc.restype = ctypes.c_void_p
_libc.malloc.argtypes = [ctypes.c_size_t]


def _http_callback(req_ptr, resp_ptr):
    """Bridges libgourou's HTTP requests (made on the native side) to Python's requests,
    the same role performHttpRequest() plays for KOReader's luasocket/luasec on-device."""
    req = req_ptr.contents
    resp = resp_ptr.contents
    url = req.url.decode("utf-8")
    headers = {"Accept": "*/*"}
    data = None
    if req.post_data and req.post_len > 0:
        data = ctypes.string_at(req.post_data, req.post_len)
        headers["Content-Length"] = str(len(data))
    if req.content_type:
        headers["Content-Type"] = req.content_type.decode("utf-8")

    try:
        r = requests.post(url, data=data, headers=headers, timeout=30) if data is not None \
            else requests.get(url, headers=headers, timeout=30)
        if r.status_code >= 400:
            resp.ok = 0
            resp.error = f"HTTP request failed ({r.status_code})".encode("utf-8")[:255]
            return
        body = r.content
        resp.body_len = len(body)
        if body:
            buf = _libc.malloc(len(body))
            ctypes.memmove(buf, body, len(body))
            resp.body = ctypes.cast(buf, ctypes.POINTER(ctypes.c_ubyte))
        else:
            resp.body = None
        resp.content_type = r.headers.get("Content-Type", "").encode("utf-8")[:127]
        resp.ok = 1
    except Exception as e:
        resp.ok = 0
        resp.error = str(e).encode("utf-8")[:255]


class AdeptClient:
    """Thin wrapper around libbookend_adept.so's C API (see native/adept_shim.h)."""

    _lib = None
    _callback_keepalive = None  # ctypes GCs a CFUNCTYPE instance with no live Python ref

    @classmethod
    def _ensure_loaded(cls):
        if cls._lib is not None:
            return
        if not os.path.exists(SO_PATH):
            raise RuntimeError(f"{SO_PATH} not found -- run build/build-desktop.sh first.")
        lib = ctypes.CDLL(SO_PATH)
        lib.koadept_set_http_callback.argtypes = [KoadeptHttpFn]
        lib.koadept_set_http_callback.restype = None
        lib.koadept_create.argtypes = [ctypes.c_char_p]
        lib.koadept_create.restype = ctypes.c_void_p
        lib.koadept_destroy.argtypes = [ctypes.c_void_p]
        lib.koadept_destroy.restype = None
        lib.koadept_is_activated.argtypes = [ctypes.c_void_p]
        lib.koadept_is_activated.restype = ctypes.c_int
        lib.koadept_sign_in.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
        lib.koadept_sign_in.restype = ctypes.c_int
        lib.koadept_activate_device.argtypes = [ctypes.c_void_p]
        lib.koadept_activate_device.restype = ctypes.c_int
        lib.koadept_fulfill.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
        lib.koadept_fulfill.restype = ctypes.c_int
        lib.koadept_last_error.argtypes = [ctypes.c_void_p]
        lib.koadept_last_error.restype = ctypes.c_char_p

        cls._callback_keepalive = KoadeptHttpFn(_http_callback)
        lib.koadept_set_http_callback(cls._callback_keepalive)
        cls._lib = lib

    def __init__(self, adept_dir=ADEPT_DIR):
        self._ensure_loaded()
        os.makedirs(adept_dir, exist_ok=True)
        self._handle = self._lib.koadept_create(adept_dir.encode("utf-8"))
        if not self._handle:
            raise RuntimeError("koadept_create failed")

    def close(self):
        if self._handle:
            self._lib.koadept_destroy(self._handle)
            self._handle = None

    def _last_error(self):
        err = self._lib.koadept_last_error(self._handle)
        return err.decode("utf-8") if err else "unknown error"

    def is_activated(self):
        return self._lib.koadept_is_activated(self._handle) != 0

    def sign_in(self, adobe_id, password):
        if self._lib.koadept_sign_in(self._handle, adobe_id.encode("utf-8"), password.encode("utf-8")) != 0:
            raise RuntimeError(self._last_error())

    def activate_device(self):
        if self._lib.koadept_activate_device(self._handle) != 0:
            raise RuntimeError(self._last_error())

    def fulfill(self, acsm_path, output_path):
        rc = self._lib.koadept_fulfill(self._handle, acsm_path.encode("utf-8"), output_path.encode("utf-8"))
        if rc != 0:
            raise RuntimeError(self._last_error())


def fulfill_acsm(acsm_path, output_path, credentials=None, log=None):
    """credentials, if given, is an (adobe_id, password) pair; otherwise signs in
    anonymously, which is enough for most library distributors. log, if given, is
    called with short progress strings."""
    def say(msg):
        if log:
            log(msg)

    client = AdeptClient()
    try:
        if not client.is_activated():
            # Adobe's own protocol requires an explicit sign-in before activation even
            # for "no real account" use -- it's what actually generates and registers
            # the device's RSA keypair with Adobe (confirmed directly in libgourou's
            # buildSignInRequest: adobeID == "anonymous" is itself a real, intended
            # sign-in method, not a way to skip signing in). Skipping straight to
            # activate_device() leaves the user's PKCS12 empty, which fails deep in
            # OpenSSL (d2i_PKCS12 on an empty buffer -- "asn1 encoding routines::wrong
            # tag") rather than with a clear error.
            if credentials:
                say("Signing in with Adobe ID...")
                client.sign_in(*credentials)
            else:
                say("Signing in anonymously...")
                client.sign_in("anonymous", "")
            say("Activating device...")
            client.activate_device()

        say("Fulfilling the loan ticket...")
        client.fulfill(acsm_path, output_path)
    finally:
        client.close()


# ─── LocalSend v2 sender (https://github.com/localsend/protocol) ───

def _local_ipv4():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("8.8.8.8", 80))  # no packet actually sent; just picks the outbound iface
        return s.getsockname()[0]
    finally:
        s.close()


def localsend_probe(host, port=LOCALSEND_PORT, timeout=0.7):
    """Returns the device's alias if host:port answers as a LocalSend receiver, else None."""
    try:
        r = requests.get(f"https://{host}:{port}/api/localsend/v2/info", timeout=timeout, verify=False)
        if r.status_code != 200:
            return None
        return r.json().get("alias", host)
    except Exception:
        return None


def localsend_scan(progress_cb=None):
    """Probes every address in this machine's /24 for a LocalSend receiver."""
    local_ip = _local_ipv4()
    prefix = local_ip.rsplit(".", 1)[0]
    found = []
    lock = threading.Lock()
    threads = []

    def worker(n):
        host = f"{prefix}.{n}"
        if host == local_ip:
            return
        alias = localsend_probe(host)
        if alias:
            with lock:
                found.append((alias, host))
        if progress_cb:
            progress_cb(n)

    for n in range(1, 255):
        t = threading.Thread(target=worker, args=(n,), daemon=True)
        threads.append(t)
        t.start()
    for t in threads:
        t.join()
    return found


def localsend_send(host, file_path, port=LOCALSEND_PORT, mime_type="application/epub+zip"):
    base = f"https://{host}:{port}/api/localsend/v2"
    file_id = str(uuid.uuid4())
    size = os.path.getsize(file_path)
    name = os.path.basename(file_path)

    prepare = {
        "info": {
            "alias": "Bookend",
            "version": "2.0",
            "deviceModel": "Bookend",
            "deviceType": "desktop",
            "fingerprint": str(uuid.uuid4()),
            "port": LOCALSEND_PORT,
            "protocol": "https",
            "download": False,
        },
        "files": {
            file_id: {"id": file_id, "fileName": name, "size": size, "fileType": mime_type},
        },
    }
    r = requests.post(f"{base}/prepare-upload", json=prepare, timeout=10, verify=False)
    if r.status_code == 204:
        raise RuntimeError("The Kobo accepted the request but wants no files.")
    if r.status_code == 403:
        raise RuntimeError("The Kobo declined the transfer. Set LocalSend to auto-accept in KOReader.")
    if r.status_code != 200:
        raise RuntimeError(f"Kobo replied HTTP {r.status_code} to prepare-upload.")

    body = r.json()
    session_id = body["sessionId"]
    token = body["files"][file_id]

    with open(file_path, "rb") as f:
        upload_r = requests.post(
            f"{base}/upload",
            params={"sessionId": session_id, "fileId": file_id, "token": token},
            data=f,
            headers={"Content-Type": mime_type},
            timeout=120,
            verify=False,
        )
    if not upload_r.ok:
        raise RuntimeError(f"Upload failed with HTTP {upload_r.status_code}.")


# ─── Remembering which address on the network was the Kobo last time ───

KOBO_IP_PATH = os.path.join(ADEPT_DIR, "kobo_ip.txt")


def load_cached_kobo_ip():
    if os.path.exists(KOBO_IP_PATH):
        with open(KOBO_IP_PATH) as f:
            return f.read().strip() or None
    return None


def save_cached_kobo_ip(host):
    os.makedirs(ADEPT_DIR, exist_ok=True)
    with open(KOBO_IP_PATH, "w") as f:
        f.write(host)


def find_kobo(log=None):
    """Tries the last-known address first (fast path, the common case), then falls
    back to scanning the network. Returns the host to use, or None if none was found."""
    def say(msg):
        if log:
            log(msg)

    cached = load_cached_kobo_ip()
    if cached and localsend_probe(cached):
        return cached

    say("Looking for your Kobo on the network...")
    found = localsend_scan()
    if not found:
        return None
    _alias, host = found[0]
    save_cached_kobo_ip(host)
    return host

