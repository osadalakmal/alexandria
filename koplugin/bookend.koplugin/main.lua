--[[--
Fulfils an Adobe ACSM download ticket entirely on-device and opens the resulting EPUB.

An ACSM file is a ticket for Adobe Content Server: even a DRM-free book still needs the
ADEPT activation/fulfilment handshake to actually download it. The real protocol work
(signing, nonces, XML envelopes, crypto) happens in libbookend_adept.so (libgourou,
LGPLv3, plus its own reference client reused almost unmodified -- see native/ and
README.md), not in this file. This file only wires that native library into KOReader:
FFI bindings, bridging libgourou's HTTP requests to KOReader's own luasocket/luasec stack
(no libcurl is vendored natively), and the file-manager integration.

The file-manager integration points below (DocumentRegistry:addAuxProvider,
util.getFileNameSuffix, self.ui:onRefresh) are confirmed against KOReader's own
archiveviewer.koplugin and hello.koplugin source. Exact on-tap behavior for a brand-new
extension with no other provider at all is NOT verified on a real device yet -- see
README.md's "Next" section.

@module koplugin.Bookend
--]]--

local DocumentRegistry = require("document/documentregistry")
local InfoMessage = require("ui/widget/infomessage")
local UIManager = require("ui/uimanager")
local WidgetContainer = require("ui/widget/container/widgetcontainer")
local ffi = require("ffi")
local util = require("util")
local _ = require("gettext")

local http = require("socket.http")
local https = require("ssl.https")
local ltn12 = require("ltn12")

local SUPPORTED_EXTENSIONS = { acsm = true }

local Bookend = WidgetContainer:extend{
    name = "bookend",
    fullname = _("Bookend"),
    is_doc_only = false,
}

-- This plugin's own directory, for the bundled native library and per-device ADEPT state
-- (device.xml, activation.xml, devicesalt -- created by libgourou itself on first use).
local function pluginDir()
    local info = debug.getinfo(1, "S")
    return info.source:match("^@(.*)/[^/]+$") or "."
end

ffi.cdef[[
typedef struct {
    const char* url;
    const char* post_data;
    int post_len;
    const char* content_type;
} KoadeptHttpRequest;

typedef struct {
    int ok;
    uint8_t* body;
    int body_len;
    char content_type[128];
    char error[256];
} KoadeptHttpResponse;

typedef void (*KoadeptHttpFn)(const KoadeptHttpRequest* req, KoadeptHttpResponse* resp);

void koadept_set_http_callback(KoadeptHttpFn fn);
void* koadept_create(const char* adept_dir);
void koadept_destroy(void* handle);
int koadept_is_activated(void* handle);
int koadept_sign_in(void* handle, const char* adobe_id, const char* password);
int koadept_activate_device(void* handle);
int koadept_fulfill(void* handle, const char* acsm_path, const char* output_path);
const char* koadept_last_error(void* handle);

void* malloc(size_t size);
]]

local adept_lib = ffi.load(pluginDir() .. "/libbookend_adept.so")

-- Bridges libgourou's HTTP requests (made on the native side) to KOReader's own luasocket/
-- luasec HTTPS client. Kept as one process-wide callback, registered once below.
local function performHttpRequest(req, resp)
    local url = ffi.string(req.url)
    local request_body = nil
    if req.post_data ~= nil and req.post_len > 0 then
        request_body = ffi.string(req.post_data, req.post_len)
    end

    local client = url:match("^https:") and https or http
    local headers = { ["Accept"] = "*/*" }
    if req.content_type ~= nil then
        headers["Content-Type"] = ffi.string(req.content_type)
    end
    if request_body then
        headers["Content-Length"] = tostring(#request_body)
    end

    local body_parts = {}
    local ok, code = client.request{
        url = url,
        method = request_body and "POST" or "GET",
        source = request_body and ltn12.source.string(request_body) or nil,
        headers = headers,
        sink = ltn12.sink.table(body_parts),
    }

    if not ok or type(code) ~= "number" or code >= 400 then
        resp.ok = 0
        local message = "HTTP request failed (" .. tostring(code) .. ")"
        ffi.copy(resp.error, message, math.min(#message, 255))
        return
    end

    local body = table.concat(body_parts)
    resp.body_len = #body
    if #body > 0 then
        resp.body = ffi.cast("uint8_t*", ffi.C.malloc(#body))
        ffi.copy(resp.body, body, #body)
    else
        resp.body = nil
    end
    resp.ok = 1
end

-- Kept as a module-level local so LuaJIT never garbage-collects this callback cdata.
local http_callback = ffi.cast("KoadeptHttpFn", performHttpRequest)
adept_lib.koadept_set_http_callback(http_callback)

function Bookend:init()
    self.adept_handle = adept_lib.koadept_create(pluginDir() .. "/adept")

    -- "Open with" entry, for when some other provider already claims .acsm (unlikely) or
    -- the file is opened via the aux-provider path rather than a plain tap.
    DocumentRegistry:addAuxProvider({
        provider_name = self.fullname,
        provider = self.name,
        order = 40,
        disable_file = true,
        disable_type = false,
    })

    -- A plain (non-aux) provider too, so the file manager's file_filter (which checks
    -- DocumentRegistry:hasProvider) shows .acsm files at all, and so a direct tap works
    -- without going through "Open with". new() never returns a real Document -- an ACSM
    -- ticket isn't one -- it just runs fulfilment and returns nil.
    DocumentRegistry:addProvider("acsm", "application/vnd.adobe.adept+xml", {
        provider = self.name,
        new = function(_, args)
            self:openFile(args and args.file)
            return nil
        end,
    }, 100)

    self.ui.menu:registerToMainMenu(self)
end

function Bookend:isFileTypeSupported(file)
    return SUPPORTED_EXTENSIONS[util.getFileNameSuffix(file):lower()] ~= nil
end

-- Entry point for the aux-provider ("Open with") path.
function Bookend:openFile(file)
    if not file then return end

    if adept_lib.koadept_is_activated(self.adept_handle) == 0 then
        -- Adobe's own protocol requires an explicit sign-in before activation even for
        -- "no real account" use -- it's what actually generates and registers the
        -- device's RSA keypair with Adobe (confirmed directly in libgourou's
        -- buildSignInRequest: adobeID == "anonymous" is itself a real, intended sign-in
        -- method, not a way to skip signing in). Skipping straight to
        -- koadept_activate_device() leaves the user's PKCS12 empty, which fails deep in
        -- OpenSSL ("asn1 encoding routines::wrong tag") rather than with a clear error --
        -- confirmed directly against Adobe's real activation server.
        -- Use the "Bookend: Adobe ID" menu entry first if your library needs a real sign-in.
        if adept_lib.koadept_sign_in(self.adept_handle, "anonymous", "") ~= 0 then
            self:showMessage(_("Could not sign in: ") .. ffi.string(adept_lib.koadept_last_error(self.adept_handle)))
            return
        end
        if adept_lib.koadept_activate_device(self.adept_handle) ~= 0 then
            self:showMessage(_("Could not activate: ") .. ffi.string(adept_lib.koadept_last_error(self.adept_handle)))
            return
        end
    end

    local out_path = file:gsub("%.acsm$", "") .. ".epub"
    local rc = adept_lib.koadept_fulfill(self.adept_handle, file, out_path)
    if rc ~= 0 then
        self:showMessage(ffi.string(adept_lib.koadept_last_error(self.adept_handle)))
        return
    end

    self:showMessage(_("Downloaded: ") .. out_path)
    if self.ui and self.ui.onRefresh then
        self.ui:onRefresh()
    end
end

function Bookend:showMessage(text)
    UIManager:show(InfoMessage:new{ text = text })
end

function Bookend:addToMainMenu(menu_items)
    menu_items.bookend = {
        text = _("Bookend: Adobe ID"),
        sorting_hint = "more_tools",
        callback = function()
            -- TODO: a real credentials dialog (MultiInputDialog). Low priority: most
            -- library distributors allow anonymous activation, so this is rarely needed.
            self:showMessage(_(
                "Adobe ID sign-in isn't wired up to a dialog yet. Most library distributors don't require one."
            ))
        end,
    }
end

function Bookend:onCloseWidget()
    if self.adept_handle then
        adept_lib.koadept_destroy(self.adept_handle)
        self.adept_handle = nil
    end
end

return Bookend
