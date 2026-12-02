#pragma once

#include <juce_core/juce_core.h>
#include "LicenseConfig.h"

/*  Talks to the Producersources license server.

    Two protocols, chosen by the caller (LicenseManager decides based on the
    PS_LICENSE_V2 build flag):

    LegacyHiseGet  — the ORIGINAL flow, unchanged, used by every shipped plugin:
        GET /auth/hise?serialNumber=&machineId=&machineOs=&secret=
        201 ok / 400 invalid / 401 banned / 404 not-found / 409 wrong-machine.

    V2SignedPost   — the hardened flow (new builds only):
        POST /auth/v2  { serialNumber, machineId, machineOs,
                         productSlug, productVersion, nonce }
        200 body: { "payload": "<signed json string>", "signature": "<hex>" }
        The plugin verifies `signature` against the embedded RSA public key,
        so a fake server / proxy returning 200 cannot forge an unlock. On ANY
        non-license failure (endpoint down, bad JSON, verify fails, key not yet
        configured) the result carries fallbackToLegacy = true and the manager
        retries the legacy protocol.

    All calls here BLOCK, so they must run on a background thread
    (LicenseManager does this). Never call from the message or audio thread.   */
struct ActivationResult
{
    bool success      = false;   // legacy: statusCode == 201 | v2: signature valid
    bool networkError = false;   // could not reach server / timeout
    bool banned       = false;   // statusCode == 401

    // Set by the v2 path when it could not complete for a NON-license reason
    // (transport error, malformed/unsigned response, public key not configured).
    // The manager treats this as "try the legacy endpoint instead".
    bool fallbackToLegacy = false;

    int          statusCode = 0;
    juce::String message;
    juce::String serverMachineId;   // machineId reported/verified by the server
    juce::String signedToken;       // v2 only: the raw verified token (for future offline re-verify)
    juce::String raw;               // raw response body (debugging)
};

class LicenseApiClient
{
public:
    enum class Protocol
    {
        LegacyHiseGet,   // original, unchanged
        V2SignedPost     // hardened, signed token
    };

    struct Request
    {
        juce::String serialNumber;
        juce::String machineId;
        juce::String machineOs;
        juce::String secret;          // legacy only

        juce::String productSlug;     // v2
        juce::String productVersion;  // v2
        juce::String nonce;           // v2 anti-replay
    };

    LicenseApiClient() = default;
    explicit LicenseApiClient (juce::String base) : baseUrl (std::move (base)) {}

    // Dispatches to the right protocol. BLOCKING.
    ActivationResult activate (const Request& req, Protocol protocol) const;

    // Kept public for callers that want the original path explicitly. BLOCKING.
    ActivationResult activateHiseGet (const Request& req) const;

private:
    ActivationResult activateV2Post (const Request& req) const;

    static ActivationResult parse (int statusCode, const juce::String& body);

    // v2 helpers.
    static ActivationResult fallback (const juce::String& reason);
    static bool verifySignature (const juce::String& payload,
                                 const juce::String& signatureHex);

    juce::String baseUrl { PS_LICENSE_BASE_URL };
    int connectionTimeoutMs = 8000;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LicenseApiClient)
};
