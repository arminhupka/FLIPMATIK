#include "LicenseManager.h"

#ifndef PS_LICENSE_SECRET
 #define PS_LICENSE_SECRET "test1"   // matches the HISE script's product secret
#endif

namespace
{
    constexpr juce::int64 kDayMs = 24LL * 60LL * 60LL * 1000LL;
    juce::int64 nowMs() { return juce::Time::getCurrentTime().toMilliseconds(); }
}

LicenseManager::LicenseManager()
{
    productName = licenseconfig::kProductName;
    productSlug = licenseconfig::kProductSlug;
    secret      = juce::String (PS_LICENSE_SECRET);
   #ifdef JucePlugin_VersionString
    productVersion = JucePlugin_VersionString;   // v2 request field; harmless for legacy
   #else
    productVersion = "0.0.0";
   #endif
    machineId   = computeMachineId();
    machineOs   = currentOs();
    setStatus ("Paste your serial number to activate " + productName + ".");
}

//==============================================================================
juce::String LicenseManager::getStatusMessage() const
{
    const juce::ScopedLock sl (statusLock);
    return statusMessage;
}

void LicenseManager::setStatus (const juce::String& s)
{
    const juce::ScopedLock sl (statusLock);
    statusMessage = s;
}

bool LicenseManager::hasStoredLicense() const
{
    return storage.load().valid;
}

LicenseApiClient::Request LicenseManager::makeRequest (const juce::String& serial) const
{
    LicenseApiClient::Request req;
    req.serialNumber   = serial;
    req.machineId      = machineId;
    req.machineOs      = machineOs;
    req.secret         = secret;          // legacy path
    req.productSlug    = productSlug;      // v2 path
    req.productVersion = productVersion;   // v2 path
    // Per-request anti-replay nonce (v2). Cheap, message/background thread only.
    auto& rng = juce::Random::getSystemRandom();
    req.nonce = juce::String::toHexString (rng.nextInt64())
              + juce::String::toHexString (rng.nextInt64());
    return req;
}

//==============================================================================
void LicenseManager::checkOnStartup()
{
    auto rec = storage.load();

    if (! rec.valid)
    {
        unlockedFlag = false;
        state = State::Locked;
        setStatus ("Paste your serial number to activate " + productName + ".");
        sendChangeMessage();
        return;
    }

    if (rec.productSlug != productSlug)
    {
        // The licence is for a DIFFERENT PRODUCT. This has to be checked
        // locally, not just by the server, because:
        //
        //   * LicenseStorage's cipher key is SHA256("PITCHFIEND-PS-LICENSE-v1"),
        //     a constant shared by EVERY Producersources plug-in, so any
        //     plug-in's license.dat decrypts here;
        //   * the only thing separating them is the folder name, and a folder
        //     is a thing a person can copy a file into;
        //   * checkOnStartup unlocks FIRST and verifies online afterwards, so
        //     there is a window even when the network is up - and offline
        //     grace means there is no window at all, just an unlock.
        //
        // So without this, anybody owning any one Producersources plug-in
        // unlocks all of them by copying a single file. This is the NEOTUNE
        // bug (ONE unlocking off Pro's licence file) and it is the same
        // client, so it was here too.
        storage.erase();
        unlockedFlag = false;
        state = State::Locked;
        setStatus ("That licence is for a different product. Please activate "
                     + productName + ".");
        sendChangeMessage();
        return;
    }

    if (rec.machineId != machineId)
    {
        // license belongs to a different machine -> drop it
        storage.erase();
        unlockedFlag = false;
        state = State::Locked;
        setStatus ("This license is tied to a different machine. Please re-activate.");
        sendChangeMessage();
        return;
    }

    // Local license matches this machine -> temporarily unlock, then verify online.
    unlockedFlag = true;
    state = State::Unlocked;
    setStatus ("License OK.");
    sendChangeMessage();

    refreshOnline();
}

void LicenseManager::activate (juce::String serialNumber)
{
    serialNumber = serialNumber.trim();
    if (serialNumber.isEmpty())
    {
        setStatus ("Please paste your serial number.");
        sendChangeMessage();
        return;
    }
    runRequest (makeRequest (serialNumber), /*isActivation*/ true);
}

void LicenseManager::refreshOnline()
{
    auto rec = storage.load();
    if (! rec.valid)
    {
        unlockedFlag = false;
        state = State::Locked;
        setStatus ("Paste your serial number to activate " + productName + ".");
        sendChangeMessage();
        return;
    }
    runRequest (makeRequest (rec.serialNumber), /*isActivation*/ false);
}

void LicenseManager::logout()
{
    storage.erase();
    unlockedFlag = false;
    state = State::Locked;
    offlineDaysLeft = 0;
    setStatus ("Logged out. Enter your serial to re-activate.");
    sendChangeMessage();
}

//==============================================================================
void LicenseManager::runRequest (LicenseApiClient::Request req, bool isActivation)
{
    checkingFlag = true;
    state = State::Checking;
    setStatus ("Connecting...");
    sendChangeMessage();

    juce::WeakReference<LicenseManager> weak (this);

    juce::Thread::launch ([weak, req, isActivation]
    {
        // Stateless client lives entirely on this background thread, so the
        // in-flight request never touches the (possibly destroyed) manager.
        LicenseApiClient client;

       #if PS_LICENSE_V2
        // Hardened path first...
        ActivationResult result = client.activate (req, LicenseApiClient::Protocol::V2SignedPost);

        // ...but if v2 could not complete for an infrastructure reason (endpoint
        // down/killed, key not configured, bad/unsigned response) drop back to
        // the proven legacy flow so a paying customer is never locked out.
        #if PS_LICENSE_V2_FALLBACK
        if (result.fallbackToLegacy)
            result = client.activate (req, LicenseApiClient::Protocol::LegacyHiseGet);
        #endif
       #else
        // Default build: legacy only == every previously shipped plugin.
        const ActivationResult result = client.activate (req, LicenseApiClient::Protocol::LegacyHiseGet);
       #endif

        juce::MessageManager::callAsync ([weak, result, req, isActivation]
        {
            if (auto* self = weak.get())
            {
                self->checkingFlag = false;
                if (isActivation) self->applyActivation (result, req);
                else              self->applyRevalidation (result);
                self->sendChangeMessage();
            }
        });
    });
}

void LicenseManager::applyActivation (const ActivationResult& result,
                                      const LicenseApiClient::Request& req)
{
    if (result.success)
    {
        LicenseRecord rec;
        rec.serialNumber      = req.serialNumber;
        rec.machineId         = machineId;
        rec.machineOs         = machineOs;
        rec.productSlug       = productSlug;
        rec.serverStatus      = "active";
        rec.lastOnlineCheckMs = nowMs();
        rec.offlineGraceEndMs = 0;
        rec.valid             = true;
        storage.save (rec);

        unlockedFlag = true;
        state = State::Unlocked;
        offlineDaysLeft = 0;
        setStatus ("License activated. Welcome to " + productName + ".");
    }
    else
    {
        unlockedFlag = false;
        state = State::Locked;
        setStatus (result.networkError
                       ? "No internet connection. Please connect and try again."
                       : result.message);
    }
}

void LicenseManager::applyRevalidation (const ActivationResult& result)
{
    if (result.networkError)
    {
        enterOfflineGrace();
        return;
    }

    if (result.success && result.serverMachineId == machineId)
    {
        auto rec = storage.load();
        if (rec.valid)
        {
            rec.lastOnlineCheckMs = nowMs();
            rec.offlineGraceEndMs = 0;   // back online -> clear any grace window
            rec.serverStatus      = "active";
            storage.save (rec);
        }
        unlockedFlag = true;
        state = State::Unlocked;
        offlineDaysLeft = 0;
        setStatus ("License OK.");
        return;
    }

    const bool revoked = result.statusCode == 409
                      || result.statusCode == 401
                      || result.statusCode == 404
                      || result.serverMachineId.isEmpty()
                      || (result.success && result.serverMachineId != machineId);

    if (revoked)
    {
        storage.erase();
        unlockedFlag = false;
        state = State::Locked;
        setStatus (result.message.isNotEmpty()
                       ? result.message
                       : "This license is no longer active on this machine.");
        return;
    }

    // Transient server error (e.g. 400/500): keep the local unlock, just note it.
    setStatus ("Couldn't fully verify the license (server error). Running on local license.");
}

void LicenseManager::enterOfflineGrace()
{
    auto rec = storage.load();
    if (! rec.valid)
    {
        unlockedFlag = false;
        state = State::Locked;
        setStatus ("Paste your serial number to activate " + productName + ".");
        return;
    }

    const juce::int64 t = nowMs();

    // Start the grace window ONCE; never reset it on subsequent offline opens.
    if (rec.offlineGraceEndMs == 0)
    {
        rec.offlineGraceEndMs = t + (juce::int64) kGraceDays * kDayMs;
        storage.save (rec);
    }

    if (t >= rec.offlineGraceEndMs)
    {
        unlockedFlag = false;
        state = State::Expired;
        offlineDaysLeft = 0;
        setStatus ("Time to verify your license expired. Connect to the internet and reauthorize " + productName + ".");
    }
    else
    {
        const int days = (int) ((rec.offlineGraceEndMs - t) / kDayMs) + 1;
        offlineDaysLeft = days;
        unlockedFlag = true;
        state = State::OfflineGrace;
        setStatus ("Looks like you went offline. Connect to the internet within "
                   + juce::String (days) + (days == 1 ? " day" : " days")
                   + " to keep " + productName + " working.");
    }
}

//==============================================================================
juce::String LicenseManager::computeMachineId()
{
    // Prefer JUCE's stable per-device ID (survives reboots, stable across DAWs).
    // (juce::OnlineUnlockStatus::MachineIDUtilities is an alternative source.)
    juce::String raw = juce::SystemStats::getUniqueDeviceID();

    if (raw.isEmpty())
        raw = juce::SystemStats::getComputerName() + "|" + juce::SystemStats::getLogonName();

    return juce::SHA256 ((raw + "|pitchfiend").toUTF8()).toHexString();
}

juce::String LicenseManager::currentOs()
{
   #if JUCE_MAC
    return "macOS";
   #elif JUCE_WINDOWS
    return "Windows";
   #elif JUCE_LINUX
    return "Linux";
   #else
    return "Other";
   #endif
}
