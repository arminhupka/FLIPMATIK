#pragma once

#include <juce_core/juce_core.h>

/*  Central license-protocol configuration + KILL SWITCH.

    This header is the single place that decides whether a build uses the
    hardened v2 signed-token flow or the legacy GET /auth/hise flow that every
    previously shipped plugin uses. It is designed so the SAFE default is the
    old, proven behavior, and so there are THREE independent ways to revert.

    ============================================================================
    REVERT GATE 1 — compile flag (rebuild):
        Build with  -DPS_LICENSE_V2=0   (or leave it undefined)
        => the client only ever calls the legacy endpoint. Byte-for-byte the
           same activation behavior as the shipped plugins. This is the default.

    REVERT GATE 2 — public key absent (no rebuild needed to stay safe):
        If kV2PublicKey below is still the placeholder, the v2 path refuses to
        run and immediately falls back to legacy. So turning V2 on before the
        server/keys exist can NEVER lock a customer out.

    REVERT GATE 3 — runtime kill switch (no rebuild, affects already-shipped
                    v2 builds in the field):
        Take the /auth/v2 endpoint offline, or make it return 503 / any non-200.
        With PS_LICENSE_V2_FALLBACK=1 (default) every deployed v2 client
        silently retries the legacy endpoint and behaves exactly as before.
    ============================================================================

    To ENABLE the hardened flow in a NEW build you must do all of:
        1. stand up POST /auth/v2 on the server,
        2. paste the JUCE RSA public key into kV2PublicKey,
        3. compile that build with -DPS_LICENSE_V2=1.
    Existing plugins are never touched by any of this.                        */

// --- Base URL override (handy for a staging/test server) --------------------
// Both the legacy and v2 paths use this. Point a test build at staging with
//   -DPS_LICENSE_BASE_URL="\"https://staging.example.com/api\""
#ifndef PS_LICENSE_BASE_URL
 #define PS_LICENSE_BASE_URL "https://license.producersources.com/api"
#endif

// --- GATE 1: master protocol switch -----------------------------------------
// 0 = legacy only (default, == every previously shipped plugin).
// 1 = try v2 signed-token, fall back to legacy on any infrastructure failure.
#ifndef PS_LICENSE_V2
 #define PS_LICENSE_V2 0
#endif

// --- GATE 3: auto-fallback on v2 failure ------------------------------------
// 1 = if the v2 path fails for a NON-license reason (endpoint down, bad JSON,
//     signature could not be verified), silently retry the legacy endpoint.
//     Keep this at 1 during the whole migration so a v2 outage can't lock out
//     paying customers. Set to 0 only once every customer is on v2 and you want
//     v2 to be mandatory (no legacy safety net).
#ifndef PS_LICENSE_V2_FALLBACK
 #define PS_LICENSE_V2_FALLBACK 1
#endif

namespace licenseconfig
{
    // JUCE RSA public key, in JUCE's "exponent,modulus" hex form (the same form
    // juce::RSAKey / the Projucer key generator produce). The server signs with
    // the matching PRIVATE key; the plugin only ever holds this public half.
    //
    // While this is the placeholder string, GATE 2 keeps the v2 path disabled
    // and the client uses legacy. Replace it only in the build where you turn
    // v2 on.
    // The PUBLIC half of the one RSA pair every v2 plug-in shares. It is
    // embedded in each binary by design, so this is not a secret - the server
    // holds the private half in LICENSE_V2_PRIVATE_KEY and signs with it.
    //
    // Rotating the private key means rebuilding EVERY v2 plug-in, so it is
    // not something to do lightly.
    //
    // While this was the placeholder, GATE 2 kept the v2 path switched off no
    // matter what the compile flag said. Setting it is what arms v2.
    inline constexpr const char* kV2PublicKey =
        "10001,c41c4c6bc47a63a83630187d21f4ea73f10c211e084e7aa587bd8ea7707a196ff33ef0c8c1d70b3c4c10b513ce2e70104c2534f05896c943cc1ccd5c2ce9586163b15a389495cb5487161f676e297f835bacd481cb98f9ed77cffae8bce251401f86e25ca3e4131bfe1140abd8c33b45896a319924f49cc178fb9f92e6e34a3f77edc20c71b0fa93b193eacb07d911adbb3ea096874516e2585c52febe306374b0b7a5ed34579f391884cb67f46e1ffdc0548fb6277ee11f4c5ac403778480b836a18a81caa415454dab85b924ddc31321cf7dc7ede0113b0d7bf711b3fb98f6500877fa0d8fa7328c63a5a7b62dd7ad5c1e6b33cffc3bbaedb641d39d1c2255";

    // ---- Per-plugin identity: set these two for THIS plugin ------------------
    // Used for the activation UI text, the license.dat storage folder, and the
    // productSlug sent to the server (must match the admin product's slug).
    // Setting them here means one file to edit per plugin — no hunting strings.
    // The slug MUST match the admin product's slug exactly. The admin
    // lowercases on save and /auth/v2 does an exact match, so a capital here
    // is an activation that always fails.
    // Where the "LICENSE MANAGER" button in the activation gate sends the user.
    //
    // NOT license.producersources.com. That host is the ADMIN panel: it serves
    // a login page and nothing else, and a customer has no account on it, so
    // sending a buyer there is a dead end dressed up as help. The key the gate
    // is asking for is printed on the WooCommerce order, which is the only
    // page a buyer can actually open and read their own licence from.
    inline constexpr const char* kAccountUrl =
        "https://producersources.com/my-account/orders/";

    inline constexpr const char* kProductName = "FLIPMATIK";
    inline constexpr const char* kProductSlug = "flipmatik";

    // v2 endpoint path, appended to the client's base URL.
    inline constexpr const char* kV2Path = "/auth/v2";

    inline bool v2KeyConfigured() noexcept
    {
        // Cheap guard: any real key is long hex with a comma; the placeholder
        // starts with "REPLACE_WITH".
        const char* k = kV2PublicKey;
        return k != nullptr
            && k[0] != '\0'
            && juce::String (k).isNotEmpty()
            && ! juce::String (k).startsWith ("REPLACE_WITH");
    }
}
