#include "LicenseApiClient.h"
#include <juce_cryptography/juce_cryptography.h>   // RSAKey, SHA256 (v2 signature verify)

//==============================================================================
ActivationResult LicenseApiClient::activate (const Request& req, Protocol protocol) const
{
    switch (protocol)
    {
        case Protocol::V2SignedPost:  return activateV2Post (req);
        case Protocol::LegacyHiseGet:
        default:                      return activateHiseGet (req);
    }
}

//==============================================================================
//  LEGACY PATH — unchanged. Every previously shipped plugin uses this.
//==============================================================================
ActivationResult LicenseApiClient::activateHiseGet (const Request& req) const
{
    // Build the GET URL with query parameters (matches the HISE script).
    juce::URL url = juce::URL (baseUrl + "/auth/hise")
                        .withParameter ("serialNumber", req.serialNumber)
                        .withParameter ("machineId",    req.machineId)
                        .withParameter ("machineOs",    req.machineOs)
                        .withParameter ("secret",       req.secret);

    juce::WebInputStream web (url, /*usePost*/ false);
    web.withConnectionTimeout (connectionTimeoutMs)
       .withNumRedirectsToFollow (3);

    if (! web.connect (nullptr))
    {
        ActivationResult r;
        r.networkError = true;
        r.message = "Could not reach the license server.";
        return r;
    }

    const int    code = web.getStatusCode();
    const juce::String body = web.readEntireStreamAsString();
    return parse (code, body);
}

ActivationResult LicenseApiClient::parse (int statusCode, const juce::String& body)
{
    ActivationResult r;
    r.statusCode = statusCode;
    r.raw        = body;

    juce::var json;
    const bool jsonOk = juce::JSON::parse (body, json).wasOk() && json.isObject();

    if (jsonOk)
    {
        r.message         = json.getProperty ("message", "").toString();
        r.serverMachineId = json.getProperty ("machineId", "").toString();
        if (json.hasProperty ("banned"))
            r.banned = (bool) json.getProperty ("banned", false);
    }

    r.success = (statusCode == 201);
    if (statusCode == 401)
        r.banned = true;

    // Friendly fallbacks if the server didn't supply a message.
    if (r.message.isEmpty())
    {
        switch (statusCode)
        {
            case 201: r.message = "License activated."; break;
            case 400: r.message = "Invalid request or serial number."; break;
            case 401: r.message = "This license is banned."; break;
            case 404: r.message = "License not found."; break;
            case 409: r.message = "License is active on another machine."; break;
            case 0:   r.message = "No response from server."; r.networkError = true; break;
            default:  r.message = "Activation failed (code " + juce::String (statusCode) + ")."; break;
        }
    }

    return r;
}

//==============================================================================
//  V2 PATH — signed token. New builds only. Safe: any non-license failure
//  returns fallbackToLegacy = true so the manager retries the legacy endpoint.
//==============================================================================
ActivationResult LicenseApiClient::fallback (const juce::String& reason)
{
    ActivationResult r;
    r.fallbackToLegacy = true;
    r.message = reason;   // for logs only; the user never sees this (we retry)
    return r;
}

ActivationResult LicenseApiClient::activateV2Post (const Request& req) const
{
    // GATE 2: if the public key hasn't been pasted in yet, do not even try v2.
    if (! licenseconfig::v2KeyConfigured())
        return fallback ("v2 public key not configured");

    // Build the JSON body.
    auto* body = new juce::DynamicObject();
    body->setProperty ("serialNumber",   req.serialNumber);
    body->setProperty ("machineId",      req.machineId);
    body->setProperty ("machineOs",      req.machineOs);
    body->setProperty ("productSlug",    req.productSlug);
    body->setProperty ("productVersion", req.productVersion);
    body->setProperty ("nonce",          req.nonce);
    const juce::String jsonBody = juce::JSON::toString (juce::var (body));

    juce::URL url = juce::URL (baseUrl + licenseconfig::kV2Path)
                        .withPOSTData (jsonBody);

    juce::WebInputStream web (url, /*usePost*/ true);
    web.withConnectionTimeout (connectionTimeoutMs)
       .withExtraHeaders ("Content-Type: application/json")
       .withNumRedirectsToFollow (3);

    // Transport failure OR the runtime kill switch (endpoint offline) -> legacy.
    // Also flag networkError so that even if legacy fallback is disabled, the
    // manager enters the normal 10-day offline grace instead of locking.
    if (! web.connect (nullptr))
    {
        ActivationResult r = fallback ("v2 endpoint unreachable");
        r.networkError = true;
        return r;
    }

    const int code = web.getStatusCode();
    const juce::String responseBody = web.readEntireStreamAsString();

    // 5xx / no status = server trouble, not a license decision -> legacy.
    if (code == 0 || code >= 500)
        return fallback ("v2 server error (code " + juce::String (code) + ")");

    juce::var json;
    if (juce::JSON::parse (responseBody, json).failed() || ! json.isObject())
        return fallback ("v2 response was not JSON");

    // Explicit, signed license rejections come back as a typed error we honor
    // (so revocation/ban still work under v2). Anything else -> fallback.
    const juce::String errorCode = json.getProperty ("error", "").toString();
    if (errorCode.isNotEmpty())
    {
        ActivationResult r;
        r.raw     = responseBody;
        r.message = json.getProperty ("message", "This license is not valid.").toString();
        if (errorCode == "banned")        { r.banned = true; r.statusCode = 401; return r; }
        if (errorCode == "not_found")     { r.statusCode = 404; return r; }
        if (errorCode == "wrong_machine") { r.statusCode = 409; return r; }
        if (errorCode == "invalid")       { r.statusCode = 400; return r; }
        // Unknown error code from the server: don't guess, fall back.
        return fallback ("v2 unknown error code: " + errorCode);
    }

    const juce::String payload   = json.getProperty ("payload", "").toString();
    const juce::String signature = json.getProperty ("signature", "").toString();

    if (payload.isEmpty() || signature.isEmpty())
        return fallback ("v2 response missing payload/signature");

    if (! verifySignature (payload, signature))
        return fallback ("v2 signature did not verify");

    // Signature is good -> the payload is authentic. Read the signed fields.
    juce::var signed_;
    if (juce::JSON::parse (payload, signed_).failed() || ! signed_.isObject())
        return fallback ("v2 signed payload not JSON");

    ActivationResult r;
    r.raw             = responseBody;
    r.signedToken     = responseBody;   // keep the whole token for future offline re-verify
    r.statusCode      = 200;
    r.serverMachineId = signed_.getProperty ("machineId", "").toString();

    // Bind the token to THIS request: right machine, right serial, not expired.
    const juce::String signedSerial = signed_.getProperty ("serialNumber", "").toString();
    const juce::int64  expiresAtMs  = (juce::int64) signed_.getProperty ("expiresAtMs", (juce::int64) 0);
    const juce::int64  nowMs        = juce::Time::getCurrentTime().toMilliseconds();

    const bool machineOk = r.serverMachineId == req.machineId;
    const bool serialOk  = signedSerial.isEmpty() || signedSerial == req.serialNumber;
    const bool notExpired = (expiresAtMs == 0) || (nowMs < expiresAtMs);

    if (machineOk && serialOk && notExpired)
    {
        r.success = true;
        r.message = "License activated.";
    }
    else
    {
        // Authentic token, but not for us (machine mismatch) or expired.
        r.success   = false;
        r.statusCode = machineOk ? 400 : 409;
        r.message   = machineOk ? "This license has expired. Please re-activate."
                                : "This license is active on another machine.";
    }

    return r;
}

//==============================================================================
//  RSA signature verification (JUCE-native, no external crypto).
//
//  Contract with the server:
//      hashHex   = SHA256(payload).toHexString()          // 64 lowercase hex
//      signature = the server signs the BigInteger(hashHex, base16) with the
//                  PRIVATE key (juce::RSAKey::applyToValue), then hex-encodes it.
//  Here we apply the PUBLIC key to the signature and check we recover hashHex.
//==============================================================================
bool LicenseApiClient::verifySignature (const juce::String& payload,
                                        const juce::String& signatureHex)
{
    // NB: name the String first. `RSAKey pub (juce::String (kV2PublicKey));`
    // can be read as a function declaration (most-vexing-parse) by some
    // toolchains and fails to compile.
    const juce::String pubKeyStr (licenseconfig::kV2PublicKey);
    juce::RSAKey pub (pubKeyStr);
    if (! pub.isValid())
        return false;

    juce::BigInteger value;
    value.parseString (signatureHex, 16);
    if (value.isZero())
        return false;

    pub.applyToValue (value);   // in-place: signature -> recovered hash integer

    const juce::String recovered = value.toString (16);
    const juce::String expected  = juce::SHA256 (payload.toRawUTF8(),
                                                 payload.getNumBytesAsUTF8()).toHexString();

    // Compare as unpadded hex, case-insensitive.
    return recovered.trimCharactersAtStart ("0")
                    .equalsIgnoreCase (expected.trimCharactersAtStart ("0"))
        && recovered.isNotEmpty();
}
